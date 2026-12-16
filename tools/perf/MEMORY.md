# Measuring the ROOTED process tree

Run on a disposable Windows account or VM with an isolated network. Restore the same synthetic profile between runs. Record the Release commit, CEF and Windows builds, CPU, RAM, GPU and driver, refresh rate, DPI, power mode, window size, theme, effects and workload. Use the main rooted.exe PID without a --type argument. Start ETW separately before launch for startup measurements.

## Capture and report

Run from the repository root in PowerShell. Replace 1234 with the test PID. Times are seconds relative to capture start. Each interval excludes its right endpoint.

```powershell
py -3.12 -m venv ..\perf-env
..\perf-env\Scripts\python -m pip install psutil
..\perf-env\Scripts\python tools/perf/rooted_memory.py collect 1234 300 ..\B-A-01.jsonl
..\perf-env\Scripts\python tools/perf/rooted_memory.py report ..\B-A-01.jsonl base:0:30 tabs10:60:90 tabs30:130:160 residual:270:300
py -3.12 -m unittest discover -s tools/perf -p test_memory.py -v
```

Keep JSONL outside the checkout. The collector samples once per second against a monotonic clock. Use [PROCESS_MEMORY_COUNTERS_EX2](https://learn.microsoft.com/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex2) to distinguish private committed bytes (PrivateUsage) from private resident memory (PrivateWorkingSetSize). Do not sum shared working sets as private allocations. Mark intervals affected by read failures or timing drift. Collect GPU counters and presentation latency separately.

## Test matrix

| Run | Sequence |
| --- | --- |
| A | Wait 120 seconds after the first usable tab and report the last 30 seconds. |
| B | Move from one tab to ten and thirty, return to one and wait 120 seconds. |
| C | Measure each panel before opening and after hiding. Repeat for 10, 50 and 100 cycles, then minimize and restore. |
| D | Compare top and bottom tabs and omnibox use at 100%, 125% and 150% scaling. |
| E | Exercise chat and downloads with 30 and 1000 entries. |
| F | Compare visualizer off and on. For one hour of video followed by five minutes of observation, use `growth:600:3600 residual:3870:3900`. |
| G | Repeat B, C and D with custom styling. |

## Native resource ownership

Track allocation, hide, reuse and destruction as distinct steps. A hidden panel can keep a CEF browser alive.

| Component | Where to inspect | Comparison |
| --- | --- | --- |
| Shell and content | shell.cc, browser creation and tab attachment | First tab, additional tabs and closing back to one |
| Menu | ShowMenu and menu_ready_ | First creation versus reuse |
| Confirmation | shell.cc, close confirmation | Cancel, reopen and exit |
| Suggestions | omnibox.cc, focus and presentation | First focus, subsequent input and dismissal |
| AI | panels.cc, ToggleAI | First use, hide, reopen and shutdown |
| Restore session | shell.cc, restore strip | With and without a restorable session |
| Error view | shell.cc, windowed CEF error page | Failed navigation and recovery |
| Audio | shell.cc, loopback and page analysis | Playback, silence and disabled visualizer |

At shutdown, follow RootedShell::CloseAll through asynchronous browser closure. Check child processes after the last callback. Compare retained memory after equivalent idle windows before identifying growth as a leak. See [frame timing](FRAMES.md) for latency analysis.
