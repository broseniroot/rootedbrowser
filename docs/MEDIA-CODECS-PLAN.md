# Windows media compatibility

The compatibility path handles selected H.264 and AAC streams when the bundled Chromium build cannot play them directly. Availability depends on Windows decoders, the installed helper and the playback path. Verify a particular site and media type before claiming support.

## Pipeline

1. The [page shim](../app/ui-source/codec-shim.js) handles supported Media Source Extensions operations. The renderer forwards work using CefProcessMessage. The original custom URL scheme was a proposal.
2. The browser bridge manages sessions and communicates with rooted_codec_host.exe over a named pipe. Follow codec_renderer.cc and codec_bridge.cc for ownership and message boundaries.
3. The [codec core](../app/src/codec/) handles fragmented MP4, video NAL units and audio samples. Windows Media Foundation decodes supported inputs. The resampler uses a Kaiser-windowed sinc filter.
4. The video and audio encoders produce VPx and Opus output for the WebM muxer. Check timestamps, segment boundaries, decoder draining and synchronization independently.
5. The helper uses a restricted low-integrity process and a Windows job. Confirm it stops with the browser and that a failed session does not block unrelated playback.

## MSE lifecycle

Exercise initialization segments, appends, seek, quality changes, end of stream and cancellation. A timestampOffset change drains pending data, resets the session and updates the actual buffers. Test abort and changeType separately. Dedicated-worker MSE behavior can differ from the main-thread path. Include live and recorded playback when checking player compatibility.

## Verification

Run the offline checks in `app/tests/codec_core_offline.py` and `app/tests/codec_pipeline_offline.py`. On Windows, verify the installer contains the helper and run `rooted_codec_host --selftest` from the installation directory. The built-in one-second clip checks H.264 and AAC together. Confirm the result reports success.

Restart ROOTED after changing compatibility settings so new renderer processes receive the configuration. Exercise an ordinary native stream and a stream requiring the helper. Compare audio synchronization, playback after seeking and CPU use during sustained playback. Check codec.log for startup failures, crashes and resource limits. A successful self-test does not establish live-site compatibility.

## Remaining coverage

Check multiple SourceBuffers, sequence mode, worker-based players and direct MP4 playback independently. Hardware acceleration, additional Windows decoder formats and high-resolution real-time encoding require separate measurements. Do not infer support for encrypted playback from a clear test clip.

## Historical record

This English edition condenses the engineering notes. The [original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/MEDIA-CODECS-PLAN.md) includes the earlier proposals, implementation details and revision history.
