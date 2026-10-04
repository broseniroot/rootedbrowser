#!/usr/bin/env python3
"""Codec core (app/src/codec) offline checks — docs/MEDIA-CODECS-PLAN.md §3.3.

1. Builds app/tests/codec_core_offline.cc with the portable codec sources
   (with ASan/UBSan when the toolchain has them) and runs the self-test:
   synthetic fMP4 streams, error paths, WebM structure, 4000 fuzzed inputs.
2. If ffmpeg/ffprobe are installed, checks against real files:
   - H.264 + AAC fragmented MP4 (regular and one-frame CMAF chunks) fed whole
     and in random small pieces: every sample (pts, dts, size, keyframe, CRC32)
     must match ffprobe;
   - the video track converted to Annex B decodes in ffmpeg without errors and
     with the same frame count;
   - VP8 and Opus WebM files re-muxed by WebmMuxer decode to bit-identical
     frames (ffmpeg framemd5).
   Without ffmpeg these steps are reported as SKIP (CI installs it).
"""
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCES = [ROOT / 'tests/codec_core_offline.cc'] + [
    ROOT / 'src/codec' / name for name in ('fmp4.cc', 'nal.cc', 'webm_muxer.cc')]
BASE_FLAGS = ['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
              '-I' + str(ROOT / 'src')]
SANITIZERS = ['-fsanitize=address,undefined', '-fno-omit-frame-pointer',
              '-fno-sanitize-recover=undefined']


def run(command, **kwargs):
    return subprocess.run([str(c) for c in command], check=True,
                          capture_output=True, text=True, **kwargs)


def build(folder):
    exe = folder / 'codec_core'
    probe_src = folder / 'probe.cc'
    probe_src.write_text('int main(){return 0;}\n')
    sanitizers = []
    try:
        run(BASE_FLAGS + SANITIZERS + [probe_src, '-o', folder / 'probe'])
        run([folder / 'probe'])
        sanitizers = SANITIZERS
    except (subprocess.CalledProcessError, OSError):
        print('note: ASan/UBSan not available, building without sanitizers')
    run(BASE_FLAGS + sanitizers + SOURCES + ['-o', exe])
    return exe


def ffprobe_packets(path):
    out = run(['ffprobe', '-v', 'error', '-show_entries',
               'packet=stream_index,pts,dts,size,flags,data_hash', '-show_data_hash',
               'CRC32', '-of', 'csv=p=0', path]).stdout
    packets = {}
    for line in out.splitlines():
        stream, pts, dts, size, flags, crc = line.split(',')
        packets.setdefault(int(stream), []).append(
            (int(dts), int(pts), int(size), flags.startswith('K'),
             crc.split(':')[1].lower()))
    return packets


def demux(exe, path, max_chunk):
    out = run([exe, 'demux', path, max_chunk]).stdout
    tracks, samples = [], {}
    for line in out.splitlines():
        parts = line.split()
        if parts[0] == 'T':
            tracks.append(parts[1:])
        else:
            track, dts, pts, _duration, key, size, crc = parts[1:]
            samples.setdefault(int(track), []).append(
                (int(dts), int(pts), int(size), key == '1', crc))
    return out, tracks, samples


def check_mp4(exe, folder):
    src = folder / 'src.mp4'
    run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i',
         'testsrc2=size=320x240:rate=30', '-f', 'lavfi', '-i',
         'sine=frequency=440:sample_rate=44100', '-t', '3', '-c:v', 'libx264',
         '-g', '30', '-pix_fmt', 'yuv420p', '-c:a', 'aac', '-b:a', '96k',
         '-ac', '2', '-movflags', 'frag_keyframe+empty_moov+default_base_moof',
         src])
    chunked = folder / 'cmaf_chunks.mp4'
    run(['ffmpeg', '-v', 'error', '-i', src, '-c', 'copy', '-movflags',
         'frag_every_frame+empty_moov+default_base_moof', chunked])
    for path in (src, chunked):
        expected = ffprobe_packets(path)
        whole, tracks, samples = demux(exe, path, 0)
        assert [t[1:3] for t in tracks] == [['video', 'h264'], ['audio', 'aac']], tracks
        assert tracks[1][7] == '2' and tracks[1][8] == '44100', tracks[1]
        for index, track_id in ((0, 1), (1, 2)):
            assert samples[track_id] == expected[index], (path.name, track_id)
        for max_chunk in (1, 5, 333, 70000):
            assert demux(exe, path, max_chunk)[0] == whole, (path.name, max_chunk)
        print(f'PASS {path.name}: {sum(map(len, samples.values()))} samples match '
              'ffprobe (whole and split appends)')
    h264 = folder / 'video.h264'
    print(run([exe, 'annexb', chunked, h264]).stdout.strip())
    decoded = subprocess.run(['ffmpeg', '-v', 'error', '-f', 'h264', '-i', str(h264),
                              '-f', 'framemd5', '-'], capture_output=True, text=True)
    assert decoded.returncode == 0 and not decoded.stderr.strip(), decoded.stderr
    frames = [l for l in decoded.stdout.splitlines() if l and not l.startswith('#')]
    assert len(frames) == len(ffprobe_packets(chunked)[0]), len(frames)
    print(f'PASS Annex B: {len(frames)} frames decode without errors')


def framemd5(path):
    out = run(['ffmpeg', '-v', 'error', '-i', path, '-f', 'framemd5', '-']).stdout
    return [l.split(',')[-1].strip() for l in out.splitlines()
            if l and not l.startswith('#')]


def check_webm(exe, folder):
    cases = {
        'vp8': ['-f', 'lavfi', '-i', 'testsrc2=size=320x240:rate=30', '-t', '3',
                '-c:v', 'libvpx', '-g', '10', '-b:v', '500k'],
        'opus': ['-f', 'lavfi', '-i', 'sine=frequency=440:sample_rate=48000',
                 '-t', '3', '-c:a', 'libopus', '-b:a', '96k'],
    }
    for name, args in cases.items():
        src = folder / f'{name}.webm'
        out = folder / f'{name}.remux.webm'
        run(['ffmpeg', '-v', 'error'] + args + [src])
        print(run([exe, 'remux', src, out]).stdout.strip())
        original, remuxed = framemd5(src), framemd5(out)
        assert original and original == remuxed, name
        print(f'PASS WebM {name}: {len(remuxed)} decoded frames identical after re-mux')


def main():
    with tempfile.TemporaryDirectory() as tmp:
        folder = pathlib.Path(tmp)
        exe = build(folder)
        result = run([exe, 'selftest'])
        print(result.stdout.strip())
        if not (shutil.which('ffmpeg') and shutil.which('ffprobe')):
            print('SKIP real-media checks: ffmpeg/ffprobe not installed')
            return 0
        try:
            check_mp4(exe, folder)
            check_webm(exe, folder)
        except subprocess.CalledProcessError as error:
            print(error.stdout, error.stderr, file=sys.stderr)
            raise
    return 0


if __name__ == '__main__':
    sys.exit(main())
