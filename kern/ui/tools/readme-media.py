#!/usr/bin/env python3
"""Screens and the tour video for the root README, from the REAL engine playing NOCTURNE.

kern-engine runs with the null audio device on a fresh data folder holding NOCTURNE, as the card
does; kern-ui renders with the theme it finds the way the card does (default.theme). The demo
mode (screens.sh) is not used: its made-up values differ from what the Force shows.

The tour is shot in four passes of the same session, each taking every fourth frame at 12 fps, as
one software-GL pass cannot keep up with 12 frames a second; the passes interleave within 20 ms.

    python3 kern/ui/tools/readme-media.py [OUT_DIR] [BUILD_DIR]     (needs ffmpeg)
    README_MP4=/path/tour.mp4 also keeps the silent MP4.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
KERN = os.path.normpath(os.path.join(HERE, '..', '..'))
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(KERN, '..', 'docs', 'media')
BUILD = sys.argv[2] if len(sys.argv) > 2 else os.path.join(KERN, 'build', 'desktop-gcc')
PROJECT = os.path.join(KERN, 'content', 'KERN-DATA', 'Projects', 'NOCTURNE')

# Both scripts start PLAY and jump the chain to slot 8 (PEAK) at once.
SCREENS = """0.3 tap play
0.6 cmd chainjump a=7 b=1
5.0 shot {o}/01-perform.png
5.3 cmd select track=9
5.5 tap note
7.0 shot {o}/02-step.png
7.3 cmd select track=10
7.5 tap edit
9.0 shot {o}/03-sound.png
9.3 tap edit
9.6 tap mixer
11.0 shot {o}/04-mixer.png
11.3 tap navigate
12.6 shot {o}/05-chain.png
12.9 tap stepseq
13.3 press shift
14.2 shot {o}/06-shift.png
14.4 release shift
"""
# A second session: the clip matrix (CLIP on PERFORM) and the MASTER pad map.
SCREENS2 = """0.3 tap play
0.6 cmd chainjump a=7 b=1
5.0 tap clip
6.5 shot {o}/07-clips.png
7.0 tap master
8.5 shot {o}/08-master.png
"""
# A third session: the effect type sheet on RETURN D (the long reverbs and MOSAIC) and the master-out spectrum.
SCREENS3 = """0.3 tap play
0.6 cmd chainjump a=7 b=1
2.0 tap mixer
2.4 tap master
2.8 tap master
3.2 tap knobs
3.6 tap knobs
4.0 tap knobs
4.4 touch q1
5.2 shot {o}/09-effects.png
5.5 untouch q1
6.0 tap master
7.0 press pad56
7.1 release pad56
10.5 shot {o}/10-spectrum.png
"""
TOUR = """0.3 tap play
0.6 cmd chainjump a=7 b=1
4.0 touch q1
4.2 turn q1 4
4.6 turn q1 4
5.0 turn q1 -3
6.2 untouch q1
6.8 tap mixer
9.3 tap clip
11.6 tap navigate
13.8 cmd select track=9
14.0 tap note
16.5 cmd select track=10
16.7 tap edit
17.5 touch q5
17.7 turn q5 6
18.2 turn q5 6
18.8 turn q5 -10
19.8 untouch q5
20.3 tap edit
20.6 tap master
22.0 tap master
22.4 tap knobs
22.7 tap knobs
23.0 tap knobs
23.4 touch q1
25.0 untouch q1
25.6 press shift
27.4 release shift
"""
FPS, PASSES, T0, T1 = 12, 4, 1.0, 27.6


def session(script_text, tmp):
    """One engine on a fresh data folder with NOCTURNE as the session's project; kern-ui runs the script."""
    data = tempfile.mkdtemp(dir=tmp)
    shutil.copytree(PROJECT, os.path.join(data, 'Projects', 'NOCTURNE'))
    if os.path.isdir(os.path.join(tmp, 'Samples')):
        shutil.copytree(os.path.join(tmp, 'Samples'), os.path.join(data, 'Samples'))
    with open(os.path.join(data, 'session.cfg'), 'w') as f:
        f.write('project=NOCTURNE\ndirty=0\nclean=1\n')
    script = os.path.join(tmp, 'script.txt')
    with open(script, 'w') as f:
        f.write(script_text)
    env = dict(os.environ, KERN_AUDIO='null')
    engine = subprocess.Popen([os.path.join(BUILD, 'kern-engine'), '--data', data], env=env,
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(1.5)
        out = subprocess.run([os.path.join(BUILD, 'kern-ui'), '--script', script],
                             capture_output=True, text=True, check=True).stdout
    finally:
        engine.terminate()
        engine.wait()
    # The factory samples the engine wrote on its first start (GRAIN's pad), kept for the next pass.
    if not os.path.isdir(os.path.join(tmp, 'Samples')):
        shutil.copytree(os.path.join(data, 'Samples'), os.path.join(tmp, 'Samples'))
    shutil.rmtree(data)
    return out


def main():
    os.makedirs(OUT, exist_ok=True)
    tmp = tempfile.mkdtemp()
    try:
        session('0.3 tap play\n1.0 tap stop\n', tmp)   # writes the factory samples once
        session(SCREENS.format(o=OUT), tmp)
        session(SCREENS2.format(o=OUT), tmp)
        session(SCREENS3.format(o=OUT), tmp)
        frames = os.path.join(tmp, 'frames')
        os.makedirs(frames)
        acts = [(float(a.split()[0]), a) for a in TOUR.splitlines() if a.strip()]
        worst = 0.0
        for k in range(PASSES):
            lines = list(acts)
            i = k
            while T0 + i / FPS < T1:
                t = T0 + i / FPS
                lines.append((t, '%.4f shot %s/f%04d.png' % (t, frames, i)))
                i += PASSES
            lines.sort(key=lambda x: x[0])
            out = session('\n'.join(l for _, l in lines) + '\n', tmp)
            for m in re.finditer(r'f(\d{4})\.png \(t=([\d.]+)s\)', out):
                worst = max(worst, float(m.group(2)) - (T0 + int(m.group(1)) / FPS))
        print('tour: frames late by %.0f ms at most' % (worst * 1000))
        mp4 = os.path.join(tmp, 'tour.mp4')
        subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-framerate', str(FPS), '-i',
                        os.path.join(frames, 'f%04d.png'), '-c:v', 'libx264', '-crf', '20', '-pix_fmt',
                        'yuv420p', mp4], check=True)
        subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', mp4, '-vf',
                        'scale=720:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=64:stats_mode=diff[p];'
                        '[b][p]paletteuse=dither=none:diff_mode=rectangle', os.path.join(OUT, 'tour.gif')],
                       check=True)
        if os.environ.get('README_MP4'):   # the silent MP4 too, for GitHub's web editor (not committed)
            shutil.copy(mp4, os.environ['README_MP4'])
    finally:
        shutil.rmtree(tmp)


if __name__ == '__main__':
    main()
