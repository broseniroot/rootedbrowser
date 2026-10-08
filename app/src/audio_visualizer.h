#ifndef ROOTED_AUDIO_VISUALIZER_H_
#define ROOTED_AUDIO_VISUALIZER_H_
// Spectrum of ROOTED's own sound for the toolbar visualizer (Settings →
// «Визуализация звука»). Windows process-loopback capture (Windows 10 2004+)
// only listens to the browser's process tree: playback itself is untouched
// (unlike CefAudioHandler, which diverts the stream). Called on the UI thread.
void RootedAudioVisualizerSetActive(bool active);
// «С учётом громкости Windows» (OWNER-REQUESTS-8.9.10.6 §4). The loopback is
// taken before the Windows mixer, so the mixer slider of ROOTED and the
// master volume / mute of the output device are read separately.
// Enabled: the monitor may run (UI thread). Off → RootedAudioWindowsVolume() = 1.
void RootedAudioVisualizerUseWindowsVolume(bool enabled);
// session × master scalar 0..1 (mute → 0). Any thread; never blocks. Starts a
// small monitor thread on demand, which stops itself ~5 s after the last call.
// Any audio API error → 1 (the visualizer then behaves as before).
float RootedAudioWindowsVolume();
#endif  // ROOTED_AUDIO_VISUALIZER_H_
