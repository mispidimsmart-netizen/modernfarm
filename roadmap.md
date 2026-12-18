# Current work

- [x] Apply AUTO safety OFF as 42°C fan + alarm only, preserving MANUAL absolute mode.
- [x] Fix refused-command replay and close setup hotspot after confirmed new WiFi.
- [x] Run 97 targeted firmware tests and compile the final V8 sketch for ESP32 (82% flash, 22% static RAM).
- [x] Backend P0/P1: /state HSI bands, numeric OTA version compare, Asia/Dhaka quiet hours, farm/shed scoping (deployed; 14 Deno + 11 Vitest tests pass).
- [x] Review fixes in V8: purge skipped with safety OFF, refusals terminal ("!" marker in cmd history), floor release restores latest operator intent (82 tests pass).
- [x] ESP32 compile of the review-fixed sketch passed (82% flash, 22% static RAM).
- [x] Frontend P1: farm/shed-scoped sensor hooks + cache, MANUAL advisory (no lock), threshold draft + Save, HSI defaults, single-writer manual toggle, offline-safe lazy routes, dev overlay out of production (529 tests pass; production build OK; Automation page checked in browser).
- [x] Independent review done (2 low findings fixed: threshold margins match the database rule; no-ack offline check per shed). Sensor reads in 14 more hooks/cards moved to selected-farm scope via lib/sensorScope.ts.
- [ ] Physical button sync clarification: awaiting the user's description of the button problem.
- [ ] Hardware verification: requires a real controller; do not treat simulated GPIO tests as a live-farm test.