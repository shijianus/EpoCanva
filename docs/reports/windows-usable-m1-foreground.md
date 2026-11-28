# Windows M1 genuine foreground verification

Environment: ordinary user token, interactive local Windows session 1, visible
window station and accessible input desktop. No system settings were changed.

`tests/windows/tsf_context_observer/observer_tests.cc` now drains creation messages
and updates the window before the single foreground request. It captures immediate
GetLastError plus foreground HWND/PID/thread before/after, root validity/visibility,
session IDs, remote-session state, station visibility and input-desktop availability.
No window titles, executable paths or user content are logged. Existing genuine
TSF A/B focus traces and strict notification assertions are unchanged.

Executed: `ctest --test-dir build/m1-product -C Release -R
'^windows.tsf_context_observer.real_focus$' -V`, exit **8**, underlying test prerequisite
failed after 2.33 seconds. `build/m1-product/real-focus-probe.log` records:
`requested=0 acquired=0 set_foreground_error=0 root_valid=1 root_visible=1
session=1 console_session=1 remote_session=0 station_visible=1 input_desktop=1`.
The foreground window/PID stayed unchanged. This establishes an OS foreground
activation restriction in the background invocation, not absent HWND construction
or an uninitialized message queue. No repeated failing focus loop was run.

Desktop automation was also unavailable: initialization of the installed Windows
UI runtime returned `failed to write kernel assets: path not found (os error 3)`.
No UI action or system repair was attempted.

`tools/product/verify_m1_desktop.ps1` is a small foreground execution entry point.
It reuses `build/m1-product`, runs the unmodified full product build/test producer,
then nine additional real_focus executions with raw verbose traces. Thus success
means one real focus pass in the full suite plus nine additional passes. It uses
the existing Git environment-preservation launcher, stops on any nonzero exit,
and never marks a failed test as passed. The user activates the test title bar and
clicks its real Start button when prompted. A/B notifications remain OS-generated.

Run from a foreground PowerShell on the unlocked desktop:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File D:\EpoGO\tools\product\verify_m1_desktop.ps1
```

Files: this report, `tests/windows/tsf_context_observer/observer_tests.cc`, and
`tools/product/verify_m1_desktop.ps1`. No test registrations changed. Script syntax
is checked locally; its successful desktop execution and 10/10 result remain
unverified until the user completes that command. The packaging gate remains
unchanged: only a current clean-SHA verified receipt can stage the product.
