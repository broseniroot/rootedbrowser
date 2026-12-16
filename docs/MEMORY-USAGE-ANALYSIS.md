# Memory use and measurement

An early Windows Task Manager observation reported a private working set of 515.5 MB for ten Brave processes and 1023.1 MB for fifteen ROOTED processes. This was an observation on one machine. It cannot establish a leak, isolate a component or predict current performance.

## What to measure

| Candidate | Experiment | Useful distinction |
| --- | --- | --- |
| CEF views retained after hiding | Open each panel once, hide it, repeat and compare after an equal idle period. | A one-time allocation differs from continuous growth. |
| Shared interface resources | Compare the first internal page with more instances of the same view. | Shared resources and private renderer heaps have different accounting. |
| Cosmetic filtering on complex pages | Repeat the same synthetic page with the same interaction sequence and controlled filtering settings. | Separate site work from filtering overhead. |
| GPU and native surfaces | Compare identical windows at different scale factors and sizes. | Physical pixel count changes buffer cost. |
| Audio and video | Compare idle, playback and visualizer-enabled intervals independently. | Account for transient decoder and analyzer buffers. |

## Lifecycle review

Start with RootedShell::Init and NewTab. Track menu creation, confirmation, omnibox, AI, session restore and error views separately. A dismissed panel can retain its browser for reuse. Observe the first opening, repeated use, hiding and final closure before changing lifetime policy.

Follow the [memory capture procedure](../tools/perf/MEMORY.md). Record the same Release revision and synthetic profile for every run. Compare private commit, private resident pages and process counts independently. Capture GPU activity separately. Retain the input journal and align it with the [frame analysis](../tools/perf/FRAMES.md).

## Evaluating changes

Measure the latency cost of releasing infrequently used panels. Compare warm reopen time, layout stability and focus restoration with the original behavior. Review code splitting and lazy initialization only after finding a measurable cost. Verify that retained callbacks and active downloads survive legitimate window changes. Report the workload, sample count and capture limitations alongside any claimed improvement.

## Historical record

This English edition condenses the engineering notes. The [original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/MEMORY-USAGE-ANALYSIS.md) includes the earlier proposals, implementation details and revision history.
