const ALLOWED_ORIGINS = new Set<string>([
  'https://farmeye.lovable.app',
  'https://farmeye.pro.bd',
  'https://modernfarm.pro.bd',
]);

const DEFAULT_ALLOW_HEADERS =
  'authorization, x-client-info, apikey, content-type, x-supabase-client-platform, x-supabase-client-platform-version, x-supabase-client-runtime, x-supabase-client-runtime-version, x-device-token';

export function isAllowedOrigin(origin: string | null): origin is string {
  if (!origin) return false;
  if (ALLOWED_ORIGINS.has(origin)) return true;
  try {
    const parsed = new URL(origin);
    if (parsed.protocol !== 'https:' || parsed.username || parsed.password || parsed.port) {
      return false;
    }
    const host = parsed.hostname.toLowerCase();
    return (
      host === 'lovable.app' ||
      host.endsWith('.lovable.app') ||
      host === 'lovable.dev' ||
      host.endsWith('.lovable.dev')
    );
  } catch {
    return false;
  }
}

export function buildCorsHeaders(
  origin: string | null,
  allowHeaders: string = DEFAULT_ALLOW_HEADERS,
): Record<string, string> {
  return {
    'Access-Control-Allow-Origin': isAllowedOrigin(origin) ? origin : 'null',
    'Vary': 'Origin',
    'Access-Control-Allow-Headers': allowHeaders,
  };
}
