# Current work

- [x] Apply AUTO safety OFF as 42°C fan + alarm only, preserving MANUAL absolute mode.
- [x] Fix refused-command replay and close setup hotspot after confirmed new WiFi.
- [x] Run 97 targeted firmware tests and compile the final V8 sketch for ESP32 (82% flash, 22% static RAM).
- [x] Backend P0/P1: /state HSI bands, numeric OTA version compare, Asia/Dhaka quiet hours, farm/shed scoping (deployed; 14 Deno + 11 Vitest tests pass).
- [x] Review fixes in V8: purge skipped with safety OFF, refusals terminal ("!" marker in cmd history), floor release restores latest operator intent (82 tests pass).
- [ ] ESP32 compile of the review-fixed sketch: running in /tmp/fwbuild; confirm result before flashing.
- [ ] Physical button sync clarification: awaiting the user's description of the button problem.
- [ ] Hardware verification: requires a real controller; do not treat simulated GPIO tests as a live-farm test.