# Frame timing and measurement boundaries

Use the [memory test scenarios](MEMORY.md) for a repeatable workload. A paint callback, requestAnimationFrame, IPC reply, UpdateLayeredWindow or DwmFlush alone cannot establish that the user saw a frame. Keep separate IDs for the action, process, surface and content. Check each action against the input journal. Smooth playback can hide a lost click.

## Capture on an isolated Windows host

Start [Windows Performance Recorder](https://learn.microsoft.com/windows-hardware/test/wpt/wpr-command-line-options) before launching the Release build. Check the installed recording profiles and use matching symbols. Record display mode, refresh rate, scale, software version and scenario. Use a single monotonic ETW/QPC time base and align phase boundaries across traces.

Follow the action from input through renderer work, paint, native composition, submission and the first useful presentation. For OSR, separate time spent copying buffers from time spent transforming and presenting cards. Compare first open, warm reopen and steady animation. For content pages, distinguish main-thread work from compositor activity. Report missing evidence as unknown.

Keep raw ETL, page contents, URLs, paths and command lines private. Share only aggregate measurements.

## Offline analysis

```powershell
py -3.12 tools/perf/rooted_frames.py osr ..\osr.log
py -3.12 tools/perf/rooted_frames.py chromium ..\renderer.json
py -3.12 tools/perf/rooted_frames.py actions ..\actions.csv
py -3.12 tools/perf/rooted_frames.py cadence ..\active.csv --hz 120
py -3.12 -m unittest discover -s tools/perf -v
```

### OSR and Chromium

Use `osr` with millisecond diagnostics from 8.9.10.17 or later. Missing log entries do not prove an event did not occur. For `chromium`, record JSON Trace Events with toplevel, devtools.timeline and blink.user_timing. Mark `rr-start` and `rr-end` on the same renderer thread. The analyzer counts complete X events starting within the window and tasks strictly longer than 50 ms. Do not sum nested durations. Measure interaction latency with actions.

### Actions

Use the header `action_id,kind,start_ms,begin_ms,paint_ms,compose_ms,submit_ms,present_ms`. Provide a unique ID, category, start and first useful presentation for each action. Leave intermediate fields blank without a proven causal link. Define the endpoints before collecting. Report each startup result and at least 200 observations per other category. An under_200 flag means insufficient data. Percentiles use the nearest rank rounded up.

### Cadence

Use `segment,vsync,content_id,copy_B`. Record every expected refresh slot during active animation at a fixed refresh rate. Start another segment for a different surface or discontinuity. Keep actual sequential refresh numbers. A confirmed miss has an empty content ID. Identical normalized images retain the same ID. Count repeated and missing frames separately. Record total copied bytes for each slot or leave the field blank if unknown. Incomplete coverage produces a null total. With variable refresh, use observed display timings.
