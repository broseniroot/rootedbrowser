#ifndef ROOTED_AUDIO_VISUALIZER_H_
#define ROOTED_AUDIO_VISUALIZER_H_
// Spectrum of ROOTED's own sound for the toolbar visualizer (Settings →
// «Визуализация звука»). Windows process-loopback capture (Windows 10 2004+)
// only listens to the browser's process tree: playback itself is untouched
// (unlike CefAudioHandler, which diverts the stream). Called on the UI thread.
void RootedAudioVisualizerSetActive(bool active);
#endif  // ROOTED_AUDIO_VISUALIZER_H_
