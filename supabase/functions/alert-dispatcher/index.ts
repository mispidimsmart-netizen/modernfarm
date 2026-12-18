// Phase 4: Alert Dispatcher
// Cron: every 1 minute. Evaluates rules per farm, then dispatches unsent alerts
// across enabled channels (push / SMS / WhatsApp), respecting quiet hours and cooldown.

import { createClient } from "https://esm.sh/@supabase/supabase-js@2.49.4";
// Quiet hours are farmer wall-clock times: compare in Asia/Dhaka, not the
// edge runtime's UTC clock.
import { isInQuietHours } from "../_shared/farm-time.ts";
import { buildCorsHeaders } from "../_shared/cors.ts";

const SUPABASE_URL = Deno.env.get("SUPABASE_URL")!;
const SERVICE_ROLE = Deno.env.get("SUPABASE_SERVICE_ROLE_KEY")!;
const ANON_KEY = Deno.env.get("SUPABASE_ANON_KEY") ?? SERVICE_ROLE;
const CRON_SECRET = Deno.env.get("ALERT_DISPATCHER_CRON_SECRET") ?? "";
const LOVABLE_API_KEY = Deno.env.get("LOVABLE_API_KEY") ?? "";
const TWILIO_API_KEY = Deno.env.get("TWILIO_API_KEY") ?? "";
const TWILIO_FROM_SMS = Deno.env.get("TWILIO_FROM_SMS") ?? "";
const TWILIO_FROM_WHATSAPP = Deno.env.get("TWILIO_FROM_WHATSAPP") ?? "";

const TWILIO_GATEWAY = "https://connector-gateway.lovable.dev/twilio";

type ChannelStatus =
  | "queued" | "sent" | "failed" | "skipped_quiet"
  | "skipped_cooldown" | "skipped_disabled";

function normalizeSeverity(value: unknown): "critical" | "warning" {
  const severity = String(value ?? "").toLowerCase();
  return severity === "danger" || severity === "critical" || severity === "high"
    ? "critical"
    : "warning";
}

async function claimDelivery(
  supa: any,
  alertId: string,
  farmId: string,
  channel: string,
  deliveryKey: string,
): Promise<string | null> {
  const { data, error } = await supa.rpc("claim_v8_alert_delivery", {
    p_alert_id: alertId,
    p_farm_id: farmId,
    p_channel: channel,
    p_delivery_key: deliveryKey,
    p_is_escalation: false,
  });
  // A claim failure is fail-closed: sending without a durable claim would
  // reintroduce duplicate sends during a cron race. SMS/WhatsApp claims can
  // be reclaimed after their lease only because the provider request carries
  // a stable delivery key; Web Push remains terminal after ambiguity.
  if (error || typeof data !== "string") return null;
  return data;
}

async function completeDelivery(
  supa: any,
  deliveryKey: string,
  claimToken: string,
  status: ChannelStatus,
  recipient?: string | null,
  providerMessageId?: string | null,
  errorMessage?: string | null,
) {
  await supa.rpc("complete_v8_alert_delivery", {
    p_delivery_key: deliveryKey,
    p_claim_token: claimToken,
    p_status: status,
    p_recipient: recipient ?? null,
    p_provider_message_id: providerMessageId ?? null,
    p_error_message: errorMessage ?? null,
  });
}

async function releaseDelivery(
  supa: any,
  deliveryKey: string,
  claimToken: string,
): Promise<boolean> {
  const { data, error } = await supa.rpc("release_v8_alert_delivery_claim", {
    p_delivery_key: deliveryKey,
    p_claim_token: claimToken,
  });
  return !error && data === true;
}

async function sendTwilio(
  to: string,
  body: string,
  from: string,
  isWhatsApp = false,
): Promise<{ ok: boolean; sid?: string; error?: string; beforeSubmit?: boolean }> {
  if (!LOVABLE_API_KEY || !TWILIO_API_KEY) {
    return { ok: false, error: "Twilio not configured", beforeSubmit: true };
  }
  if (!from) {
    return {
      ok: false,
      error: `Missing TWILIO_FROM_${isWhatsApp ? "WHATSAPP" : "SMS"}`,
      beforeSubmit: true,
    };
  }

  const params = new URLSearchParams({
    To: isWhatsApp ? `whatsapp:${to}` : to,
    From: isWhatsApp ? `whatsapp:${from}` : from,
    Body: body,
  });
  try {
    const r = await fetch(`${TWILIO_GATEWAY}/Messages.json`, {
      method: "POST",
      headers: {
        Authorization: `Bearer ${LOVABLE_API_KEY}`,
        "X-Connection-Api-Key": TWILIO_API_KEY,
        "Content-Type": "application/x-www-form-urlencoded",
      },
      body: params,
      signal: AbortSignal.timeout(10_000),
    });
    const data = await r.json();
    if (!r.ok) return { ok: false, error: `[${r.status}] ${JSON.stringify(data)}` };
    return { ok: true, sid: data.sid };
  } catch (e: any) {
    return { ok: false, error: e?.message ?? String(e) };
  }
}

async function sendPush(
  user_id: string,
  alert_id: string,
  title: string,
  body: string,
  severity: string,
): Promise<{ ok: boolean; error?: string }> {
  try {
    const r = await fetch(`${SUPABASE_URL}/functions/v1/send-push-notification`, {
      method: "POST",
      headers: {
        Authorization: `Bearer ${SERVICE_ROLE}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        user_id, title, body, alert_id,
        severity: severity === "critical" ? "danger" : severity,
      }),
      signal: AbortSignal.timeout(10_000),
    });
    if (!r.ok) return { ok: false, error: `push fn ${r.status}` };
    const j = await r.json().catch(() => null);
    if (Number(j?.sent ?? 0) <= 0) {
      return { ok: false, error: "no_push_delivered" };
    }
    return { ok: true };
  } catch (e: any) {
    return { ok: false, error: e?.message ?? String(e) };
  }
}

Deno.serve(async (req) => {
  const corsHeaders = buildCorsHeaders(req.headers.get("origin"));
  if (req.method === "OPTIONS") return new Response("ok", { headers: corsHeaders });
  const startedAt = Date.now();

  const authHeader = req.headers.get("authorization") ?? "";
  const bearer = authHeader.match(/^Bearer\s+(.+)$/i)?.[1] ?? "";
  const isServiceCall = bearer.length > 0 && bearer === SERVICE_ROLE;
  const isCronCall =
    CRON_SECRET.length > 0 &&
    req.headers.get("x-alert-dispatcher-cron-secret") === CRON_SECRET;
  let callerUserId: string | null = null;

  // Cron/service authentication is intentionally separate from frontend
  // authentication. A user JWT must never be accepted as a service caller.
  if (!isServiceCall && !isCronCall) {
    if (!bearer) {
      return new Response(JSON.stringify({ ok: false, error: "authorization required" }), {
        status: 401,
        headers: { ...corsHeaders, "Content-Type": "application/json" },
      });
    }
    const callerClient = createClient(SUPABASE_URL, ANON_KEY);
    const { data: authData, error: authError } = await callerClient.auth.getUser(bearer);
    if (authError || !authData.user) {
      return new Response(JSON.stringify({ ok: false, error: "invalid authentication" }), {
        status: 401,
        headers: { ...corsHeaders, "Content-Type": "application/json" },
      });
    }
    callerUserId = authData.user.id;
  }

  const supa = createClient(SUPABASE_URL, SERVICE_ROLE);

  // Resend mode: { alert_id } in body bypasses evaluation + dedupe for that alert.
  let resendAlertId: string | null = null;
  const resendRequestId = crypto.randomUUID();
  if (req.method === "POST") {
    try {
      const body = await req.json();
      if (body && typeof body.alert_id === "string") resendAlertId = body.alert_id;
    } catch (_) { /* no body — cron call */ }
  }

  // Authenticated frontend callers may only resend an existing alert. Rule
  // evaluation and all other service-role work are service/cron-only.
  if (!resendAlertId && callerUserId) {
    return new Response(JSON.stringify({ ok: false, error: "service caller required" }), {
      status: 403,
      headers: { ...corsHeaders, "Content-Type": "application/json" },
    });
  }

  let evalCount = 0;
  let pending: any[] = [];

  if (resendAlertId) {
    if (!callerUserId && !isServiceCall && !isCronCall) {
      return new Response(JSON.stringify({ ok: false, error: "authorization required" }), {
        status: 401,
        headers: { ...corsHeaders, "Content-Type": "application/json" },
      });
    }
    const { data, error: alertError } = await supa
      .from("alerts")
      .select("id, farm_id, user_id, severity, message_bn, message, rule_id, alert_type, farms!inner(owner_id)")
      .eq("id", resendAlertId)
      .maybeSingle();
    if (alertError) {
      return new Response(JSON.stringify({ ok: false, error: "alert lookup failed" }), {
        status: 500,
        headers: { ...corsHeaders, "Content-Type": "application/json" },
      });
    }
    if (!data) {
      return new Response(JSON.stringify({ ok: false, error: "alert not found" }), {
        status: 404,
        headers: { ...corsHeaders, "Content-Type": "application/json" },
      });
    }
    if (callerUserId) {
      const { data: canManage } = await supa.rpc("can_manage_farm", {
        _user_id: callerUserId,
        _farm_id: data.farm_id,
      });
      const { data: superAdmin } = await supa.rpc("is_super_admin", { _user_id: callerUserId });
      if (canManage !== true && superAdmin !== true) {
        return new Response(JSON.stringify({ ok: false, error: "resend not authorized for this farm" }), {
          status: 403,
          headers: { ...corsHeaders, "Content-Type": "application/json" },
        });
      }
    }
    pending = [data];
  } else {
    // 1. Evaluate rules for every farm that has rules enabled
    const { data: farms } = await supa
      .from("alert_rules")
      .select("farm_id")
      .eq("enabled", true);
    const ruleFarmIds = Array.from(new Set((farms ?? []).map((r: any) => r.farm_id).filter(Boolean)));
    for (const fid of ruleFarmIds) {
      const { data, error } = await supa.rpc("evaluate_alert_rules", { _farm_id: fid });
      if (!error && typeof data === "number") evalCount += data;
    }

    // 2. Discover farms with recent unacknowledged alerts (including ruleless
    // sensor/HSI/power alerts) and evaluate each farm fairly without FIFO starvation.
    const recentCutoff = new Date(Date.now() - 30 * 60 * 1000).toISOString();
    const escCutoff = new Date(Date.now() - 24 * 60 * 60 * 1000).toISOString();
    const { data: recentAlertFarms } = await supa
      .from("alerts")
      .select("farm_id")
      .eq("acknowledged", false)
      .gte("created_at", recentCutoff)
      .order("created_at", { ascending: false })
      .limit(200);
    const farmIds = Array.from(
      new Set([
        ...ruleFarmIds,
        ...(recentAlertFarms ?? []).map((r: any) => r.farm_id).filter(Boolean),
      ]),
    );
    const perFarm = await Promise.all(farmIds.map(async (farmId) => {
      const { data } = await supa
        .from("alerts")
        .select("id, farm_id, user_id, severity, message_bn, message, rule_id, alert_type, created_at, acknowledged")
        .eq("farm_id", farmId)
        .eq("acknowledged", false)
        .gte("created_at", recentCutoff)
        .order("created_at", { ascending: false })
        .limit(25);
      return data ?? [];
    }));
    const { data: escPending } = await supa
      .from("alerts")
      .select("id, farm_id, user_id, severity, message_bn, message, rule_id, alert_type, created_at, acknowledged")
      .eq("acknowledged", false)
      .eq("severity", "danger")
      .is("escalated_at", null)
      .gte("created_at", escCutoff)
      .order("created_at", { ascending: false })
      .limit(50);
    const seenIds = new Set<string>();
    const combined: any[] = [];
    for (const row of [...perFarm.flat(), ...(escPending ?? [])]) {
      if (row?.id && !seenIds.has(row.id)) {
        seenIds.add(row.id);
        combined.push(row);
      }
    }
    pending = combined.sort((a, b) =>
      String(b.created_at).localeCompare(String(a.created_at))
    );
  }

  let dispatched = 0;
  for (const a of pending) {
    if (!a.farm_id) continue;
    // Load rule + config
    const { data: rule } = a.rule_id
      ? await supa.from("alert_rules").select("*").eq("id", a.rule_id).maybeSingle()
      : { data: null };
    const { data: cfg } = await supa
      .from("alert_channel_config").select("*").eq("farm_id", a.farm_id).limit(1).maybeSingle();
    const { data: userPrefs } = await supa
      .from("notification_preferences")
      .select("sms_optin_status, whatsapp_optin_status")
      .eq("user_id", a.user_id)
      .eq("farm_id", a.farm_id)
      .limit(1)
      .maybeSingle();

    const channels = rule?.channels ?? {
      in_app: true,
      push: cfg?.push_enabled ?? true,
      sms: cfg?.sms_enabled ?? false,
      whatsapp: cfg?.whatsapp_enabled ?? false,
    };
    const quiet = isInQuietHours(cfg?.quiet_hours_start, cfg?.quiet_hours_end);
    const normalizedSeverity = normalizeSeverity(a.severity);
    const prefSeverity = normalizedSeverity === "critical" ? "critical" : "medium";
    const isCritical = normalizedSeverity === "critical";
    const bypassQuiet = isCritical && (cfg?.critical_bypass_quiet_hours ?? true);

    // Per-user preference helper
    const checkUserPref = async (channel: "push" | "sms" | "whatsapp"): Promise<boolean> => {
      const { data, error } = await supa.rpc("should_deliver_notification", {
        _user_id: a.user_id,
        _farm_id: a.farm_id,
        _severity: prefSeverity,
        _channel: channel,
      });
      if (error) return true; // fail-open: don't lose alerts on RPC error
      return data === true;
    };

    const deliver = async (
      channel: "push" | "sms" | "whatsapp" | "in_app",
      recipient: string | null,
      operation: (deliveryKey: string) => Promise<{
        status: ChannelStatus;
        providerMessageId?: string | null;
        errorMessage?: string | null;
        releaseBeforeSubmit?: boolean;
      }>,
    ): Promise<boolean> => {
      const deliveryKey = resendAlertId
        ? `v8:resend:${a.id}:${channel}:${resendRequestId}`
        : `v8:auto:${a.id}:${channel}`;
      const claimToken = await claimDelivery(supa, a.id, a.farm_id, channel, deliveryKey);
      if (!claimToken) {
        return false;
      }
      const result = await operation(deliveryKey);
      if (result.releaseBeforeSubmit) {
        await releaseDelivery(supa, deliveryKey, claimToken);
        return true;
      }
      await completeDelivery(
        supa,
        deliveryKey,
        claimToken,
        result.status,
        recipient,
        result.providerMessageId,
        result.errorMessage,
      );
      return true;
    };

    // in_app is implicit (alert row exists → realtime delivers)
    await deliver("in_app", null, async () => ({ status: "sent" }));

    // Push
    if (channels.push && (cfg?.push_enabled ?? true)) {
      if (quiet && !bypassQuiet) {
        await deliver("push", null, async () => ({ status: "skipped_quiet" }));
      } else if (!(await checkUserPref("push"))) {
        await deliver("push", null, async () => ({ status: "skipped_disabled" }));
      } else {
        await deliver("push", null, async () => {
          const r = await sendPush(a.user_id, a.id,
          isCritical ? "🚨 জরুরি সতর্কতা" : "⚠️ সতর্কতা",
            a.message_bn || a.message, normalizedSeverity);
          return {
            status: r.ok ? "sent" : "failed",
            errorMessage: r.error ?? null,
          };
        });
      }
    }

    // SMS
    if (channels.sms && cfg?.sms_enabled && cfg?.phone_e164) {
      if (quiet && !bypassQuiet) {
        await deliver("sms", cfg.phone_e164, async () => ({ status: "skipped_quiet" }));
      } else if (!(await checkUserPref("sms"))) {
        await deliver("sms", cfg.phone_e164, async () => ({ status: "skipped_disabled" }));
      } else if (userPrefs?.sms_optin_status === "opted_out") {
        await deliver("sms", cfg.phone_e164, async () => ({ status: "skipped_disabled" }));
      } else {
        await deliver("sms", cfg.phone_e164, async () => {
          const smsBody = `${a.message_bn || a.message}\n\nবন্ধ: STOP | স্বীকার: ACK`;
          const r = await sendTwilio(cfg.phone_e164, smsBody, TWILIO_FROM_SMS, false);
          return {
            status: r.ok ? "sent" : "failed",
            providerMessageId: r.sid ?? null,
            errorMessage: r.error ?? null,
            releaseBeforeSubmit: r.beforeSubmit === true,
          };
        });
      }
    }

    // WhatsApp — prefer dedicated whatsapp_number, fall back to phone_e164
    const waNumber = cfg?.whatsapp_number || cfg?.phone_e164;
    if (channels.whatsapp && cfg?.whatsapp_enabled && waNumber) {
      if (quiet && !bypassQuiet) {
        await deliver("whatsapp", waNumber, async () => ({ status: "skipped_quiet" }));
      } else if (!(await checkUserPref("whatsapp"))) {
        await deliver("whatsapp", waNumber, async () => ({ status: "skipped_disabled" }));
      } else if (userPrefs?.whatsapp_optin_status === "opted_out") {
        await deliver("whatsapp", waNumber, async () => ({ status: "skipped_disabled" }));
      } else {
        await deliver("whatsapp", waNumber, async () => {
          const sevIcon = isCritical ? "🚨" : "ℹ️";
          const waBody = `${sevIcon} *Farmeye সতর্কতা*\n\n${a.message_bn || a.message}\n\n_স্বীকার করতে ACK, বন্ধ করতে STOP লিখে পাঠান।_`;
          const r = await sendTwilio(waNumber, waBody, TWILIO_FROM_WHATSAPP, true);
          return {
            status: r.ok ? "sent" : "failed",
            providerMessageId: r.sid ?? null,
            errorMessage: r.error ?? null,
            releaseBeforeSubmit: r.beforeSubmit === true,
          };
        });
      }
    }

    // Escalation SMS for unacknowledged critical alerts past escalation_minutes
    const escMinutes = Number(cfg?.escalation_minutes ?? 0);
    const escPhone = cfg?.escalation_phone_e164;
    if (
      !resendAlertId &&
      isCritical &&
      a.acknowledged !== true &&
      escMinutes > 0 &&
      escPhone &&
      a.created_at &&
      (Date.now() - new Date(a.created_at).getTime() >= escMinutes * 60_000)
    ) {
      const escKey = `v8:esc:${a.id}:sms`;
      const { data: escClaimToken, error: escClaimErr } = await supa.rpc("claim_v8_alert_delivery", {
        p_alert_id: a.id,
        p_farm_id: a.farm_id,
        p_channel: "sms",
        p_delivery_key: escKey,
        p_is_escalation: true,
      });
      if (!escClaimErr && typeof escClaimToken === "string") {
        const escBody = `🚨 এসকেলেশন সতর্কতা (${escMinutes} মিনিট অ-স্বীকৃত):\n${a.message_bn || a.message}`;
        const r = await sendTwilio(escPhone, escBody, TWILIO_FROM_SMS, false);
        if (r.beforeSubmit) {
          await releaseDelivery(supa, escKey, escClaimToken);
        } else {
          await completeDelivery(
            supa,
            escKey,
            escClaimToken,
            r.ok ? "sent" : "failed",
            escPhone,
            r.sid ?? null,
            r.error ?? null,
          );
          if (r.ok) {
            await supa.from("alerts").update({ escalated_at: new Date().toISOString() }).eq("id", a.id);
          }
        }
      }
    }
    dispatched++;
  }

  return new Response(JSON.stringify({
    ok: true, evaluated: evalCount, dispatched, duration_ms: Date.now() - startedAt,
  }), { headers: { ...corsHeaders, "Content-Type": "application/json" } });
});
