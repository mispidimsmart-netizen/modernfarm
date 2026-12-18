import { assertEquals } from "https://deno.land/std@0.224.0/assert/mod.ts";
import { farmTimeHHMM, isInQuietHours } from "./farm-time.ts";
import { compareVersionCore, isVersionNewer, meetsMinimumVersion } from "./semver.ts";

// 16:30 UTC = 22:30 in Dhaka; 20:00 UTC = 02:00 next day in Dhaka.
const at = (iso: string) => new Date(iso);

Deno.test("farm time is Asia/Dhaka (UTC+6), not the runtime clock", () => {
  assertEquals(farmTimeHHMM(at("2026-12-18T16:30:00Z")), "22:30");
  assertEquals(farmTimeHHMM(at("2026-12-18T20:00:00Z")), "02:00");
});

Deno.test("quiet hours 22:00–06:00 follow the farmer's clock", () => {
  assertEquals(isInQuietHours("22:00", "06:00", at("2026-12-18T16:30:00Z")), true);  // 22:30 Dhaka
  assertEquals(isInQuietHours("22:00:00", "06:00:00", at("2026-12-18T20:00:00Z")), true); // 02:00 Dhaka
  assertEquals(isInQuietHours("22:00", "06:00", at("2026-12-18T04:00:00Z")), false); // 10:00 Dhaka
  // 23:00 UTC is "quiet" on a UTC clock but 05:00→ still quiet; 01:00 UTC = 07:00 Dhaka is not.
  assertEquals(isInQuietHours("22:00", "06:00", at("2026-12-18T01:00:00Z")), false);
  assertEquals(isInQuietHours(null, "06:00", at("2026-12-18T20:00:00Z")), false);
});

Deno.test("firmware versions compare numerically", () => {
  assertEquals(isVersionNewer("8.9.10", "8.9.2"), true);
  assertEquals(isVersionNewer("8.9.2", "8.9.10"), false);
  assertEquals(isVersionNewer("8.10.0", "8.9.9"), true);
  assertEquals(isVersionNewer("v8.9.3", "8.9.2-manual-absolute"), true);
  // A build label alone never makes a board look outdated.
  assertEquals(isVersionNewer("8.9.2", "8.9.2-manual-absolute"), false);
  assertEquals(isVersionNewer("garbage", "8.9.2"), false);
  assertEquals(compareVersionCore("8.9.2", "8.9.2"), 0);
  assertEquals(meetsMinimumVersion("8.9.10", "8.9.2"), true);
  assertEquals(meetsMinimumVersion("8.9.1", "8.9.2"), false);
});
