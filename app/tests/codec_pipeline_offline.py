#!/usr/bin/env python3
"""Codec pipeline (session -> VP9/Opus -> WebM) offline checks.

docs/MEDIA-CODECS-PLAN.md §9 steps 3-5. Media Foundation exists only on
Windows, so here rooted_codec_host is built against app/tests/
codec_fake_decoders.cc (synthetic NV12 / PCM output with the same timing,
reordering and keyframe flags as the real stream) and the real libvpx,
libopus, fMP4/MP4 demuxers and WebM muxer.

Checks for fragmented MP4, progressive MP4 and one-frame CMAF chunks fed in
small appends:
  - one VP9 frame per input video sample, timestamps strictly increasing;
  - output keyframes exactly at input IDR frames;
  - Opus packets continuous (20 ms spacing), audio length matches input;
  - ffmpeg decodes both WebM files without errors;
  - resolution switch (ROOTED_FAKE_SWITCH_AT) produces a valid second init;
  - timeline restart: the same fMP4 appended twice (init + fragments from 0
    again, no reset) - what Twitch does after a long pause - is transcoded
    twice, the second run starting with a keyframe.
SKIP when g++, libvpx/libopus headers or ffmpeg/ffprobe are missing.
"""
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
CODEC = ROOT / 'src/codec'
SOURCES = [CODEC / n for n in (
    'fmp4.cc', 'nal.cc', 'webm_muxer.cc', 'vpx_encoder.cc', 'opus_encoder.cc',
    'resampler.cc', 'session.cc', 'selftest.cc', 'mp4_file.cc', 'codec_host_main.cc',
    'codec_host_ipc.cc')] + [ROOT / 'tests/codec_fake_decoders.cc']
BASE_FLAGS = ['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
              '-I' + str(ROOT / 'src')]
SANITIZERS = ['-fsanitize=address,undefined', '-fno-omit-frame-pointer',
              '-fno-sanitize-recover=undefined']
LIBS = ['-lvpx', '-lopus']
EBML_MAGIC = bytes.fromhex('1a45dfa3')


def run(command, **kwargs):
    return subprocess.run([str(c) for c in command], check=True,
                          capture_output=True, text=True, **kwargs)


def build(folder):
    probe = folder / 'probe.cc'
    probe.write_text('#include <vpx/vpx_encoder.h>\n#include <opus/opus.h>\n'
                     'int main(){return vpx_codec_version()>0 && '
                     'opus_get_version_string() ? 0 : 1;}\n')
    try:
        run(BASE_FLAGS + [probe, '-o', folder / 'probe'] + LIBS)
    except (subprocess.CalledProcessError, OSError):
        return None
    sanitizers = []
    try:
        run(BASE_FLAGS + SANITIZERS + [probe, '-o', folder / 'probe_san'] + LIBS)
        run([folder / 'probe_san'])
        sanitizers = SANITIZERS
    except (subprocess.CalledProcessError, OSError):
        print('note: ASan/UBSan not available, building without sanitizers')
    exe = folder / 'codec_host'
    run(BASE_FLAGS + sanitizers + SOURCES + ['-o', exe] + LIBS)
    return exe


def packets(path, stream):
    out = run(['ffprobe', '-v', 'error', '-select_streams', stream,
               '-show_entries', 'packet=pts_time,flags', '-of', 'csv=p=0',
               path]).stdout
    result = []
    for line in out.splitlines():
        pts, flags = line.split(',')[:2]
        result.append((float(pts), flags.startswith('K')))
    return result


def split_segments(path):
    """A format/resolution switch starts a new WebM init segment inline (MSE
    accepts that); ffmpeg needs every segment as a separate file."""
    data = path.read_bytes()
    starts = [i for i in range(len(data)) if data.startswith(EBML_MAGIC, i)]
    assert starts and starts[0] == 0, path.name
    parts = []
    for n, (a, b) in enumerate(zip(starts, starts[1:] + [len(data)])):
        part = path.with_name(f'{path.stem}.part{n}.webm')
        part.write_bytes(data[a:b])
        parts.append(part)
    return parts


def decode_clean(path):
    r = subprocess.run(['ffmpeg', '-v', 'error', '-i', str(path), '-f', 'null', '-'],
                       capture_output=True, text=True)
    assert r.returncode == 0 and not r.stderr.strip(), (path.name, r.stderr)


def make_clips(folder):
    common = ['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i',
              'testsrc2=size=640x360:rate=30', '-f', 'lavfi', '-i',
              'sine=frequency=440:sample_rate=44100', '-t', '4', '-c:v', 'libx264',
              '-bf', '2', '-g', '45', '-keyint_min', '45', '-sc_threshold', '0',
              '-pix_fmt', 'yuv420p', '-c:a', 'aac', '-ac', '2']
    clips = {
        'frag': ['-movflags', 'frag_keyframe+empty_moov+default_base_moof'],
        'prog': ['-movflags', '+faststart'],
        # Low-latency CMAF chunks come without B-frames (ffmpeg's
        # frag_every_frame muxer also writes broken dts for B-frame streams).
        'cmaf': ['-bf', '0', '-movflags',
                 'frag_every_frame+empty_moov+default_base_moof'],
    }
    paths = {}
    for name, extra in clips.items():
        paths[name] = folder / f'{name}.mp4'
        run(common + extra + [paths[name]])
    return paths


def check(exe, name, src, folder, chunk, env=None):
    base = folder / f'out_{name}'
    out = run([exe, '--file', src, base, '--chunk', chunk],
              env=dict(os.environ, **(env or {}))).stdout
    result = json.loads(out.strip().splitlines()[-1])
    assert result['ok'] and not result['error'], result
    video, audio = pathlib.Path(f'{base}.video.webm'), pathlib.Path(f'{base}.audio.webm')
    decode_clean(audio)
    out_video = []
    for part in split_segments(video):
        decode_clean(part)
        out_video += packets(part, 'v:0')
    src_video = sorted(packets(src, 'v:0'))
    # ffmpeg's frag_every_frame muxer sometimes writes two samples with the
    # same tfdt (it varies from run to run); one frame per timestamp survives.
    src_times = sorted({round(t, 3) for t, _ in src_video})
    assert len(out_video) == len(src_times), (name, len(out_video), len(src_times))
    times = [t for t, _ in out_video]
    assert all(b > a for a, b in zip(times, times[1:])), name
    src_keys = [round(t, 3) for t, k in src_video if k]
    out_keys = [round(t, 3) for t, k in out_video if k]
    # A hole in the source timeline (see above) forces a keyframe right after
    # it, by design: MSE would otherwise skip to the next keyframe.
    # The host's threshold is 1.5 frames of its fps estimate, so holes of
    # 1.5-1.9 frames may or may not get one.
    step = sorted(b - a for a, b in zip(src_times, src_times[1:]))[len(src_times) // 2]
    gaps = list(zip(src_times, src_times[1:]))
    required = set(src_keys) | {b for a, b in gaps if b - a > 1.9 * step}
    optional = {b for a, b in gaps if 1.4 * step < b - a <= 1.9 * step}
    if env is None:
        assert required <= set(out_keys) <= required | optional, \
            (name, out_keys, sorted(required), sorted(optional))
    out_audio = packets(audio, 'a:0')
    gaps = [b[0] - a[0] for a, b in zip(out_audio, out_audio[1:])]
    assert gaps and max(abs(g - 0.02) for g in gaps) < 0.0015, (name, max(gaps), min(gaps))
    src_len = float(run(['ffprobe', '-v', 'error', '-select_streams', 'a:0',
                         '-show_entries', 'stream=duration', '-of', 'csv=p=0',
                         src]).stdout.strip() or 0)
    out_len = len(out_audio) * 0.02
    if src_len:
        assert abs(out_len - src_len) < 0.1, (name, out_len, src_len)
    print(f'PASS {name}: {len(out_video)} VP9 frames, keyframes {out_keys}, '
          f'{len(out_audio)} Opus packets, decoded cleanly')
    return out_video


def check_restart(exe, src, folder):
    twice = folder / 'restart.mp4'
    twice.write_bytes(src.read_bytes() * 2)
    base = folder / 'out_restart'
    out = run([exe, '--file', twice, base, '--chunk', 9000],
              env=dict(os.environ, ROOTED_CODEC_DEBUG='1'))
    result = json.loads(out.stdout.strip().splitlines()[-1])
    assert result['ok'] and not result['error'], result
    assert 'timeline went back' in out.stderr, out.stderr[-500:]
    src_count = len({round(t, 3) for t, _ in packets(src, 'v:0')})
    video = packets(pathlib.Path(f'{base}.video.webm'), 'v:0')
    audio = packets(pathlib.Path(f'{base}.audio.webm'), 'a:0')
    restart = next(i for i in range(1, len(video)) if video[i][0] < video[i - 1][0])
    assert video[restart][1] and video[0][1], (restart, video[restart])
    # Frames still inside the decoder at the jump are dropped (old timeline).
    assert src_count * 2 - 8 <= len(video) <= src_count * 2, (len(video), src_count)
    assert any(b[0] < a[0] for a, b in zip(audio, audio[1:])), 'audio did not restart'
    print(f'PASS timeline restart: {len(video)} VP9 frames for 2x{src_count}, '
          f'keyframe at restart {video[restart][0]:.3f} s, {len(audio)} Opus packets')


def main():
    if not shutil.which('g++'):
        print('SKIP: g++ not installed')
        return 0
    keep = os.environ.get('ROOTED_CODEC_TEST_DIR')  # keep outputs for debugging
    with tempfile.TemporaryDirectory() as tmp:
        folder = pathlib.Path(keep or tmp)
        folder.mkdir(parents=True, exist_ok=True)
        exe = build(folder)
        if exe is None:
            print('SKIP: libvpx/libopus development files not installed')
            return 0
        if not (shutil.which('ffmpeg') and shutil.which('ffprobe')):
            print('SKIP real-media checks: ffmpeg/ffprobe not installed')
            return 0
        try:
            clips = make_clips(folder)
            for name, path in clips.items():
                check(exe, name, path, folder, 9000)
            check(exe, 'frag_tiny_appends', clips['frag'], folder, 777)
            switched = check(exe, 'resolution_switch', clips['frag'], folder, 9000,
                             env={'ROOTED_FAKE_SWITCH_AT': '2'})
            parts = split_segments(folder / 'out_resolution_switch.video.webm')
            sizes = [run(['ffprobe', '-v', 'error', '-select_streams', 'v:0',
                          '-show_entries', 'stream=width,height', '-of', 'csv=p=0',
                          part]).stdout.strip() for part in parts]
            assert sizes == ['640,360', '320,180'] and switched, sizes
            print(f'PASS resolution switch: init segments {sizes}')
            check_restart(exe, clips['frag'], folder)
        except subprocess.CalledProcessError as error:
            print(error.stdout, error.stderr, file=sys.stderr)
            raise
    return 0


if __name__ == '__main__':
    sys.exit(main())
