# Host logic tests

These tests run on the PC and do not require the STM32 board. They compile the actual firmware logic modules with GCC (MinGW on Windows; the Ubuntu GitHub Actions runner uses the system GCC).

## test_logic.c

Covers:

- exact six-digit password matching;
- virtual password window matching;
- matching either of two passwords;
- CRC-16/CCITT-FALSE validation.

Build and run:

```powershell
gcc -std=c99 -Wall -Wextra -Werror `
    -I ..\System `
    test_logic.c ..\System\password.c ..\System\crc.c `
    -o test_logic.exe
.\test_logic.exe
```

Result: 20 tests run, 0 failed.

## test_app.c

Uses `App/app.c` and `System/password.c` with mocked OLED, keypad, RFID, AS608, BLE serial module (broadcast name HC-06, driver name `BspHc06`), relay, storage and clock. The mock header in `tests/host_include/stm32f10x.h` replaces the STM32 device header on the PC.

It covers:

- boot screen and default state;
- admin/user password and virtual password unlock;
- 5-failure/60-second lockout;
- admin menu authentication;
- changing the admin password and requesting a Flash save;
- card add, card unlock, unknown card rejection and card delete;
- fingerprint enrollment, unlock and delete;
- Bluetooth STATUS, OPEN, LOCK and wrong-password commands;
- Bluetooth AUTH/LOGOUT administrator session, 30-second idle timeout, refresh, lockout invalidation and leave-LOCKED invalidation;
- Bluetooth remote password change, card list/delete, fingerprint list/delete, and unauthenticated rejection;
- Bluetooth fingerprint add: `FP ADD`/`FP CAPTURE`/`FP CANCEL`, two-step capture, ID allocation, local polling suppression, release wait, capacity/module errors, session timeout invalidation and save-failure rollback;
- Bluetooth password failures sharing the global five-failure lockout with the keypad;
- OLED timeout and wake;
- auto-lock;
- whole-screen OLED character snapshots for locked/password/menu/enroll/lockout/unlocked states;
- exact Bluetooth response strings for STATUS, errors, AUTH, lists and LOGOUT.

The mock `BspRfid_ReadUid()` deliberately advances the simulated clock by 2 ms when a card is read. This reproduces the timing condition that previously caused an unsigned elapsed-time underflow after a card event. The current 186 tests pass with this latency and therefore serve as a regression check for the `App_Loop()` timestamp refresh fix.

Build and run:

```powershell
gcc -std=c99 -Wall -Wextra `
    -I ..\tests\host_include -I ..\App -I ..\System -I ..\Hardware `
    test_app.c ..\App\app.c ..\System\password.c `
    -o test_app.exe
.\test_app.exe
```

Result: 186 tests run, 0 failed.

Note: these tests verify software state-machine behavior. They do not replace real checks of OLED, keypad, RC522, AS608, relay, Flash, BLE serial module, or the phone-side BLE app.

## test_as608.c

The AS608 driver test is separate from `test_app.c` because the state-machine test mocks `BspAs608_*`. It compiles the real `Hardware/bsp_as608.c` and provides a fake USART2 response queue.

It covers:

- default AS608 password verification;
- parsing the 4-byte Search response (page and score);
- no-match confirmation and preserving caller output values.

This test was added after hardware testing revealed that `BspAs608_Command()` set `*response_length = 0` before copying the response data, which discarded the Search page/score and made every fingerprint comparison fail. The test would fail against the old implementation.

Build and run:

```powershell
gcc -std=c99 -Wall -Wextra -Werror `
    -I host_include -I ..\Hardware -I ..\System `
    test_as608.c ..\Hardware\bsp_as608.c `
    -o test_as608.exe
.\test_as608.exe
```

Result: 6 tests run, 0 failed.

Combined host test result: 20 logic + 186 state-machine + 6 AS608 driver = 212 tests, 0 failed.
