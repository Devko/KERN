"""The printable KERN STEP cheat sheet: the Force's controls with what each does. Not product code.

    python3 docs/tools/cheatsheet.py           check coverage, write the SVGs and the HTML, and the PDF
                                               using Node with Playwright and Chromium
    python3 docs/tools/cheatsheet.py --check   verify coverage and all published files

Source of truth: the control map in kern/personalities/step/bindings.cpp. The test
kern/tests/test_surface_binding_dump.cpp writes it as text to docs/cheatsheet/bindings.txt and fails
when the table and that file differ. This script reads the file, and every element below names the
bindings it shows (by "controls|trigger|modifier|modes", the file's first four fields). The check
fails when a binding is shown nowhere (and not in IGNORED) or an element names a binding that no
longer exists, so a changed control map cannot leave the sheet behind silently.

The panel drawing is KERN's own schematic of the Force, arranged like kern-vsurface's panel
(kern/vsurface/panel.cpp): Q-Links on top, the pads with the launch column on their right and the two
track rows below, edit and transport buttons on the left, modes, arrows, jog and crossfader on the
right. Positions are approximate. No Akai artwork.

Output (docs/cheatsheet/): kern-cheatsheet-1-panel.svg, -2-pads.svg, -3-pages.svg, kern-cheatsheet.html
(the three as A4 landscape pages), kern-cheatsheet.pdf and bindings.md (the whole map as tables).
"""
import argparse
import hashlib
import html
from pathlib import Path
import shutil
import tempfile
import os
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
OUT = os.path.join(ROOT, 'docs', 'cheatsheet')
DUMP = os.path.join(OUT, 'bindings.txt')
W, H = 1400, 990          # one A4 landscape page (297 x 210 mm): 0.212 mm a unit
FONT = "Inter, 'Helvetica Neue', Helvetica, Arial, sans-serif"

# Colours of the tags in front of a line: what has to be held or pressed first.
TAG = {
    None: '#111111',
    'SHIFT': '#c26a00', 'HOLD': '#1f5fbf', 'DELETE': '#c0262d', 'COPY': '#2f7d32', 'SELECT': '#2f7d32',
    'EDIT': '#2f7d32', 'BROWSER': '#7b3fa0', 'NOTE': '#555555', 'NAVIGATE': '#555555', 'MENU': '#555555',
    'MATRIX': '#555555', 'CLIP': '#555555', 'TOUCH': '#1f5fbf', 'TURN': '#111111',
}

# Bindings deliberately not on the sheet, with the reason.
IGNORED = {
    'SCREENSTEP|press|-|all': 'sent by the touchscreen only (a step held on screen), no panel control',
}


# ---------------------------------------------------------------- the control map

def load_bindings():
    keys = {}
    with open(DUMP, encoding='utf-8') as f:
        for line in f:
            if line.startswith('#') or not line.strip():
                continue
            parts = [p.strip() for p in line.rstrip('\n').split(' | ')]
            keys['|'.join(parts[:4])] = parts
    return keys


# ---------------------------------------------------------------- SVG helpers

def esc(s):
    return html.escape(s, quote=True)


def text_w(s, size, bold=False):
    """A rough width of s in units (no font metrics here): wide enough for Arial and Inter."""
    w = 0.0
    for ch in s:
        if ch in 'il.,:;|!\'1 ()[]/-':
            w += 0.32
        elif ch.isupper() or ch in 'mwMW@%':
            w += 0.68
        else:
            w += 0.55
    return w * size * (1.06 if bold else 1.0)


def wrap(words_line, width, size, first_indent=0.0):
    """Splits one string into lines no wider than width (the first line starts after first_indent)."""
    out, cur, avail = [], '', width - first_indent
    for word in words_line.split(' '):
        trial = word if not cur else cur + ' ' + word
        if text_w(trial, size) <= avail or not cur:
            cur = trial
        else:
            out.append(cur)
            cur, avail = word, width
    if cur:
        out.append(cur)
    return out


class Svg:
    def __init__(self, w=W, h=H):
        self.w, self.h, self.parts = w, h, []

    def add(self, s):
        self.parts.append(s)

    def rect(self, x, y, w, h, fill='#ffffff', stroke='#222222', sw=1.2, r=5, dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ''
        self.add(f'<rect x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" rx="{r}" fill="{fill}" '
                 f'stroke="{stroke}" stroke-width="{sw}"{d}/>')

    def circle(self, cx, cy, r, fill='#ffffff', stroke='#222222', sw=1.2):
        self.add(f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{r:.1f}" fill="{fill}" stroke="{stroke}" stroke-width="{sw}"/>')

    def text(self, x, y, s, size=11, bold=False, fill='#111111', anchor='start', italic=False):
        fw = ' font-weight="700"' if bold else ''
        fs = ' font-style="italic"' if italic else ''
        self.add(f'<text x="{x:.1f}" y="{y:.1f}" font-size="{size}"{fw}{fs} fill="{fill}" '
                 f'text-anchor="{anchor}">{esc(s)}</text>')

    def lines(self, x, y, w, items, size=10.5, lead=1.22, max_h=None):
        """items: (tag, text). Each item starts on a new line with its tag in colour; wraps within w.
        Returns the y below the last line."""
        lh = size * lead
        for tag, s in items:
            tag_txt = (tag + ' ') if tag and tag not in ('TURN',) else ''
            tw = text_w(tag_txt, size, True)
            rows = wrap(s, w, size, tw)
            for i, row in enumerate(rows):
                if max_h is not None and y + lh > max_h + 0.5:
                    return y
                y += lh
                if i == 0 and tag_txt:
                    self.add(f'<text x="{x:.1f}" y="{y:.1f}" font-size="{size}"><tspan font-weight="700" '
                             f'fill="{TAG.get(tag, "#111")}">{esc(tag_txt)}</tspan><tspan fill="#111111">'
                             f'{esc(row)}</tspan></text>')
                else:
                    self.text(x, y, row, size)
        return y

    def lines_height(self, w, items, size=10.5, lead=1.22):
        n = 0
        for tag, s in items:
            tag_txt = (tag + ' ') if tag and tag not in ('TURN',) else ''
            n += len(wrap(s, w, size, text_w(tag_txt, size, True)))
        return n * size * lead

    def render(self):
        return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {self.w} {self.h}" width="297mm" '
                f'height="210mm" font-family="{FONT}">\n<rect width="{self.w}" height="{self.h}" fill="#ffffff"/>\n'
                + '\n'.join(self.parts) + '\n</svg>\n')


SHOWN = {}   # binding key -> where it is shown
OVERFLOW = []   # boxes whose text did not fit


def claim(where, keys):
    for k in keys:
        SHOWN.setdefault(k, []).append(where)


def button(s, x, y, w, h, name, items, keys, accent='#222222', size=10, name_size=12, bar=18):
    """A panel button: its printed name in a dark bar, what it does below. Text that does not fit is
    an error (the sheet must not drop a function silently)."""
    s.rect(x, y, w, h, '#ffffff', '#333333', 1.2, 6)
    s.add(f'<path d="M{x:.1f},{y + 6:.1f} a6,6 0 0 1 6,-6 h{w - 12:.1f} a6,6 0 0 1 6,6 v{bar - 6} h{-w:.1f} z" '
          f'fill="{accent}"/>')
    s.text(x + 7, y + bar - 4, name, name_size - 1, True, '#ffffff')
    end = s.lines(x + 6, y + bar + 1, w - 11, items, size, max_h=y + h - 2)
    need = s.lines_height(w - 11, items, size)
    if end - (y + bar + 1) + 0.5 < need:
        OVERFLOW.append(f'{name}: {need:.0f} units of text in {h - bar - 3:.0f}')
    claim(name, keys)


def header(s, title, sub, page):
    s.text(20, 34, title, 24, True)
    s.text(20 + text_w(title, 24, True) + 14, 34, sub, 12, False, '#555555')
    s.text(W - 20, 34, f'KERN STEP  {page} / 3', 12, True, '#555555', 'end')
    # tag legend
    legend = (('SHIFT', 'SHIFT held'), ('HOLD', 'this held + ...'), ('DELETE', 'DELETE held'),
              ('COPY', 'COPY / SELECT / EDIT held'), ('BROWSER', 'preset browser open'))
    x = W - 20 - sum(text_w(t + ' ' + w_, 10.5) + 22 for t, w_ in legend) + 22
    for tag, what in legend:
        s.add(f'<text x="{x}" y="58" font-size="10.5"><tspan font-weight="700" fill="{TAG[tag]}">{tag}</tspan>'
              f'<tspan fill="#555555"> {esc(what)}</tspan></text>')
        x += text_w(tag + ' ' + what, 10.5) + 22
    s.add(f'<line x1="20" y1="66" x2="{W - 20}" y2="66" stroke="#999" stroke-width="0.8"/>')


def footer(s, note):
    s.text(20, H - 12, note, 9, False, '#777777')


# ---------------------------------------------------------------- page 1: the panel

def page_panel():
    s = Svg()
    header(s, 'KERN STEP on the Force', 'every button, knob and fader. Tap a mode button = latch it, hold = peek.', 1)

    # Q-Links across the top, above the pads
    qx0, qy, qx1 = 350, 76, 1028
    s.rect(qx0, qy, qx1 - qx0, 186, '#f6f6f6', '#bbbbbb', 1, 8)
    s.text(qx0 + 10, qy + 17, 'Q-LINKS 1-8', 12.5, True)
    s.text(qx0 + 10 + text_w('Q-LINKS 1-8 ', 12.5, True), qy + 17, 'touch-sensitive, endless, an OLED above each', 10.5,
           False, '#555555')
    for k in range(8):
        cx = qx0 + 36 + k * 52
        s.rect(cx - 23, qy + 26, 46, 15, '#222222', '#222222', 1, 2)
        s.text(cx, qy + 37, f'Q{k + 1}', 9, True, '#ffffff', 'middle')
        s.circle(cx, qy + 61, 15, '#ffffff', '#333333', 1.4)
        s.add(f'<line x1="{cx}" y1="{qy + 48}" x2="{cx}" y2="{qy + 56}" stroke="#333" stroke-width="2"/>')
    s.lines(qx0 + 10, qy + 80, 410, [
        ('TURN', 'Turn: the page\'s parameter (SHIFT: fine). Track banks SOUND, FILTER/AMP, FX/SENDS, TRIG, '
                 'INSERT 1 / 2 (KNOBS: next); MIXER, MASTER, PERFORM and the rest: page 3.'),
        ('TOUCH', 'show the value'),
        ('SHIFT', '+ touch, let go unturned: the saved value (step: lock)'),
        ('DELETE', '+ touch: clear that knob\'s recorded moves'),
    ], 9.6)
    s.lines(qx0 + 440, qy + 24, qx1 - qx0 - 450, [
        ('HOLD', 'steps + turn: lock on them'),
        ('HOLD', 'track button + turn: that track'),
        ('HOLD', 'scene (LAUNCH 4 / 5, ASSIGN A / B) + turn: edit it'),
        ('HOLD', 'NOTE, TAP TEMPO or ARP + turn: their page'),
        ('HOLD', 'KNOBS + touch Q-Link n: bank n; Q8 = PERFORM'),
        (None, 'Recording: turns record locks; SHIFT + touch erases them as the playhead passes'),
    ], 9.6)
    claim('Q-Links', ['Q1..Q8|turn|-|all', 'Q1..Q8|touch|-|all', 'Q1..Q8|touch|SHIFT|all', 'Q1..Q8|touch|DELETE|all',
                      'Q1..Q8|turn|hold step|all', 'Q1..Q8|turn|hold track|all', 'Q1..Q8|turn|hold scene|all',
                      'Q1..Q8|touch|hold KNOBS|all'])

    # Left block: edit, tempo, transport
    bw, bh, L0, L1, gap = 159, 73, 20, 185, 5
    y = 76
    B = lambda x, yy, n, it, k, a='#333333': button(s, x, yy, bw, bh, n, it, k, a, 9.6, 12)
    B(L0, y, 'NAVIGATE', [(None, 'the chain (song) on the pads'), ('HOLD', '+ pattern: append it'),
                          ('SHIFT', 'XYFX: XY on the pads')],
      ['NAVIGATE|press|-|all', 'NAVIGATE|press|SHIFT|all', 'NAVIGATE|press|browser|all'])
    B(L1, y, 'KNOBS', [(None, 'next bank (PERFORM: back)'), ('HOLD', '+ touch Q-Link n: bank n'),
                       ('SHIFT', 'macro learns'), ('COPY', 'AUTO MACROS')],
      ['KNOBS|press|-|all', 'KNOBS|press|SHIFT|all', 'KNOBS|press|COPY|all'])
    y += bh + gap
    B(L0, y, 'MENU', [(None, 'project, set list, settings, find (tabs); again: back'), ('SHIFT', 'next song at the line; again: cancel')],
      ['MENU|press|-|all', 'MENU|press|SHIFT|all'])
    B(L1, y, 'EDIT', [(None, 'tap: editor on the screen'), ('HOLD', '+ track: its settings'),
                      ('HOLD', '+ scene button: capture'), ('SHIFT', 'SAMPLE EDIT page')],
      ['EDIT|press|-|all', 'TRACK1..TRACK8|press|EDIT|all', 'LAUNCH4..LAUNCH5|press|EDIT|all', 'ASSIGNA..ASSIGNB|press|EDIT|all',
       'EDIT|press|SHIFT|all'])
    y += bh + gap
    B(L0, y, 'LOAD', [(None, 'project list (as MENU)'), ('SHIFT', 'preset browser'), ('BROWSER', 'load and close')],
      ['LOAD|press|-|all', 'LOAD|press|SHIFT|all', 'LOAD|press|browser|all'])
    B(L1, y, 'SAVE', [(None, 'save the project'), ('SHIFT', 'save as PROJECT nn'), ('BROWSER', 'save user preset')],
      ['SAVE|press|-|all', 'SAVE|press|SHIFT|all', 'SAVE|press|browser|all'])
    y += bh + gap
    B(L0, y, 'UNDO', [(None, 'undo'), ('SHIFT', 'redo')], ['UNDO|press|-|all', 'UNDO|press|SHIFT|all'])
    B(L1, y, 'DELETE', [('HOLD', '+ target: clear it (track, pattern: twice)'),
                        (None, '+ MASTER, MUTE, REC, touch: there')],
      ['DELETE|press|-|all', 'DELETE|press|hold scene|all'], '#c0262d')
    y += bh + gap
    B(L0, y, 'COPY', [('HOLD', '+ source, then targets: step, track, pattern'),
                      ('HOLD', '+ REC: CAPTURE the notes played')], ['COPY|press|-|all', 'REC|press|COPY|all'], '#2f7d32')
    B(L1, y, 'SELECT', [('HOLD', '+ target: hold it, no toggle or launch'), ('HOLD', '+ REC: QUANTIZE (EDIT: HUMANIZE)')],
      ['SELECT|press|-|all', 'REC|press|SELECT|all', 'REC|press|EDIT|all'], '#2f7d32')
    y += bh + gap
    B(L0, y, 'SHIFT', [(None, 'hold: the second functions, listed on the screen; + turn: fine')],
      ['SHIFT|press|-|all'], '#c26a00')
    B(L1, y, 'TAP TEMPO', [(None, 'tap'), ('HOLD', '+ Q1-Q4: tempo, ramp'), ('SHIFT', 'tempo, click, clock page')],
      ['TAPTEMPO|press|-|all', 'TAPTEMPO|press|SHIFT|all', 'JOG|turn|hold TAP|all', 'Q1..Q8|turn|hold TAP|all', 'JOGPUSH|press|hold TAP|all'])
    y += bh + gap
    B(L0, y, 'ARP', [(None, 'tap: arp on / off'), ('HOLD', 'arp page on the Q-Links'), ('SHIFT', 'arp page latched')],
      ['ARP|press|-|all', 'ARP|press|SHIFT|all', 'Q1..Q8|turn|hold ARP|all'])
    B(L1, y, 'STOP ALL', [(None, 'tracks stop at the line; again: cancel'), ('SHIFT', 'PANIC, keeps playing')],
      ['STOPALL|press|-|all', 'STOPALL|press|SHIFT|all'], '#c0262d')
    y += bh + gap
    B(L0, y, 'REC', [(None, 'overdub by default; again: stop'), ('SHIFT', 'record settings'),
                     ('DELETE', 'clear recorded moves')],
      ['REC|press|-|all', 'REC|press|SHIFT|all', 'REC|press|DELETE|all'], '#c0262d')
    B(L1, y, 'STOP', [(None, 'stop; stopped: PANIC, to the top'), ('SHIFT', 'stop, panic, to the top')],
      ['STOP|press|-|all', 'STOP|press|SHIFT|all'])
    y += bh + gap
    B(L0, y, 'PLAY', [(None, 'play / continue'), ('SHIFT', 'play from the top')], ['PLAY|press|-|all', 'PLAY|press|SHIFT|all'], '#2f7d32')
    y += bh + gap + 6
    # assign function buttons, left of the track rows
    button(s, L0, y, bw, 100, 'MUTE   SOLO', [(None, 'the assign row\'s function; hold: peek'),
                                           ('DELETE', 'clear every mute / solo at the line'),
                                           ('SHIFT', 'SOLO: the row sets the cue (3/4)')],
           ['MUTE..CLIPSTOP|press|-|all', 'MUTE..SOLO|press|DELETE|all', 'SOLO|press|SHIFT|all'], '#c26a00', 9.6, 12)
    button(s, L1, y, bw, 88, 'REC ARM   CLIP STOP', [(None, 'the assign row\'s function; hold: peek'),
                                                    (None, 'REC ARM: the row picks the record target')], [], '#c26a00', 9.6, 12)

    # Pads, launch column, track rows
    px0, py0, pc = 350, 274, 55
    s.rect(px0, py0 - 4, pc * 8 + 2, pc * 8 + 4, '#f3f3f3', '#bbbbbb', 1, 6)
    for r in range(8):
        for c in range(8):
            fill = '#e3ecf7' if r < 4 else '#f7efe0'
            s.rect(px0 + 4 + c * pc, py0 + r * pc, pc - 6, pc - 6, fill, '#9aa4b0', 0.8, 4)
    cx = px0 + pc * 4
    s.rect(cx - 150, py0 + pc * 2 - 30, 300, 58, '#ffffff', '#9aa4b0', 1, 6)
    s.text(cx, py0 + pc * 2 - 6, 'PADS 8 x 8', 17, True, '#223', 'middle')
    s.text(cx, py0 + pc * 2 + 16, 'what they do in each mode: page 2', 11.5, False, '#223', 'middle')
    s.rect(cx - 170, py0 + pc * 6 - 30, 340, 58, '#ffffff', '#9aa4b0', 1, 6)
    s.text(cx, py0 + pc * 6 - 8, 'STEP SEQ: rows 1-4 steps, rows 5-8 keys', 11.5, False, '#223', 'middle')
    s.text(cx, py0 + pc * 6 + 13, 'any mode: hold LAUNCH 4 / 5 + pad 1-8 = stored scene', 10.5, False, '#223', 'middle')

    lx, lw, lh = px0 + pc * 8 + 10, 1028 - (px0 + pc * 8 + 10), pc - 3
    launch = [
        ('LAUNCH 1', [(None, 'steps 1-32; hold + step: length'), ('NOTE', 'note repeat; NAV: chain, SHIFT: end'),
                      ('CLIP', 'HOLD; SHIFT ARR REC; EDIT AUTO')],
         ['LAUNCH1..LAUNCH2|press|-|STEP,MATRIX', 'PAD1..PAD32|press|hold LAUNCH 1/2|STEP',
          'PAD1..PAD64|press|hold LAUNCH 1/2|MATRIX', 'LAUNCH1|press|-|NOTE', 'LAUNCH1|press|-|NAVIGATE', 'LAUNCH1|press|SHIFT|NAVIGATE',
          'LAUNCH1|press|-|CLIP', 'LAUNCH1|press|SHIFT|CLIP', 'LAUNCH1|press|DELETE|CLIP', 'LAUNCH1|press|EDIT|CLIP']),
        ('LAUNCH 2', [(None, 'steps 33-64; hold + step: length'), ('NOTE', 'repeat rate up (SHIFT: down)'),
                      ('CLIP', 'NEXT (SHIFT now); DEL: clear AUTO')],
         ['LAUNCH2|press|-|NOTE', 'LAUNCH2|press|SHIFT|NOTE', 'LAUNCH2|press|-|CLIP', 'LAUNCH2|press|DELETE|CLIP']),
        ('LAUNCH 3', [(None, 'FILL while held'), ('SHIFT', 'FILL latched')], ['LAUNCH3|press|-|all', 'LAUNCH3|press|SHIFT|all']),
        ('LAUNCH 4', [(None, 'scene A at the line (SHIFT: now)'), ('HOLD', '+ Q-Link: edit; + pad 1-8: stored')],
         ['LAUNCH4..LAUNCH5|press|-|all', 'PAD1..PAD8|press|hold scene|all']),
        ('LAUNCH 5', [(None, 'scene B, as LAUNCH 4'), ('DELETE', '+ 4 / 5: clear; EDIT +: capture')],
         ['LAUNCH4..LAUNCH5|press|DELETE|all']),
        ('LAUNCH 6', [(None, 'beat repeat 1/8 while held'), ('SHIFT', 'an octave down (6-8)')],
         ['LAUNCH6..LAUNCH8|press|-|all', 'LAUNCH6..LAUNCH8|press|SHIFT|all']),
        ('LAUNCH 7', [(None, 'beat repeat 1/16'), ('HOLD', '+ LEFT / RIGHT: rate')], ['LEFT..RIGHT|press|hold repeat|all']),
        ('LAUNCH 8', [(None, 'beat repeat 1/32')], []),
    ]
    for i, (n, it, k) in enumerate(launch):
        button(s, lx, py0 + i * pc, lw, lh, n, it, k, '#555555', 9.2, 10.5, 14)

    ty = py0 + pc * 8 + 6
    lq = ['NONE', '8 BAR', '4 BAR', '2 BAR', '1 BAR', '1/4', '1/8', '1/16']
    for i in range(8):
        x = px0 + 4 + i * pc
        s.rect(x, ty, pc - 6, 30, '#ffffff', '#333333', 1.1, 4)
        s.text(x + (pc - 6) / 2, ty + 13, f'TRACK {i + 1}', 8.6, True, '#111', 'middle')
        s.text(x + (pc - 6) / 2, ty + 25, lq[i], 8.6, True, TAG['SHIFT'], 'middle')
        s.rect(x, ty + 35, pc - 6, 22, '#eef6ee', '#333333', 1.1, 4)
        s.text(x + (pc - 6) / 2, ty + 50, f'ROW {i + 1}', 8.6, False, '#111', 'middle')
    s.lines(lx, ty - 6, lw, [
        (None, 'TRACK: select (bank of 8)'),
        ('SHIFT', 'launch quantize, printed'),
        ('HOLD', '+ Q-Link: that track'),
        ('DELETE', 'clear (twice); COPY: copy'),
        ('ASSIGN A / B', 'held: that track on the crossfader side (again: off)'),
    ], 9.4)
    s.lines(px0 + 4, ty + 60, 670, [(None, 'Assign row (lower): MUTE, SOLO, REC ARM or CLIP STOP the track, as MUTE / SOLO / '
                                           'REC ARM / CLIP STOP set it. Mutes and solos wait for the launch line.')], 10)
    claim('track rows', ['TRACK1..TRACK8|press|-|all', 'TRACK1..TRACK8|press|SHIFT|all', 'TRACK1..TRACK8|press|SELECT|all',
                         'TRACK1..TRACK8|press|DELETE|all', 'TRACK1..TRACK8|press|COPY|all', 'ASSIGNROW1..ASSIGNROW8|press|-|all',
                         'TRACK1..TRACK8|press|hold scene|all'])

    # Right block
    rx, rw, rh = 1040, 108, 74
    modes = [
        ('LAUNCH', [(None, 'patterns, as CLIP [A62]')], ['LAUNCHMODE|press|-|all', 'LAUNCHMODE|press|browser|all']),
        ('MATRIX', [(None, '8 tracks x 8 steps')], ['MATRIX|press|-|all']),
        ('CLIP', [(None, 'patterns, perform pads'), ('SHIFT', 'track settings')], ['CLIP|press|-|all', 'CLIP|press|SHIFT|all']),
        ('NOTE', [(None, 'keys or drums'), ('HOLD', 'note page'), ('SHIFT', 'latched')],
         ['NOTE|press|-|all', 'NOTE|press|SHIFT|all', 'Q1..Q8|turn|hold NOTE|all']),
        ('STEP SEQ', [(None, 'steps (home)'), ('TWICE', 'note grid'), ('SHIFT', 'velocity, speed, play')], ['STEPSEQ|press|-|all', 'STEPSEQ|press|SHIFT|all']),
        ('MIXER', [(None, 'levels; KNOBS: pan, sends'), ('SHIFT', 'MOD page')], ['MIXER|press|-|all', 'MIXER|press|SHIFT|all']),
        ('MASTER', [(None, 'master, perform'), ('SHIFT', 'RESAMPLE'), ('DELETE', 'RESET PERFORM')],
         ['MASTER|press|-|all', 'MASTER|press|SHIFT|all', 'MASTER|press|DELETE|all']),
    ]
    for i, (n, it, k) in enumerate(modes):
        c, r = i % 3, i // 3
        button(s, rx + c * (rw + 8), 76 + r * (rh + 6), rw, rh, n, it, k, '#444444', 9.2, 11)
    claim('mode buttons', ['MENU..STEPSEQ|press|browser|all'])
    s.lines(rx + rw + 10, 76 + 2 * (rh + 6) - 2, 2 * rw + 6, [
        (None, 'Mode buttons: tap = latch, hold = peek, SHIFT = the mode\'s settings.'),
        ('BROWSER', 'a mode button cancels: the sound as it was'),
    ], 9.4)
    y2 = 76 + 3 * (rh + 6)
    button(s, rx, y2, 166, 80, 'ASSIGN A / B', [(None, 'scene A / B, as LAUNCH 4 / 5'), ('SHIFT', 'that scene now'),
                                                ('DELETE', 'clear')],
           ['ASSIGNA..ASSIGNB|press|-|all', 'ASSIGNA..ASSIGNB|press|DELETE|all'],
           '#c26a00', 9.4, 11)
    button(s, rx + 174, y2, 166, 80, '-  /  +', [(None, 'previous / next preset of the selected track'), ('SHIFT', 'category')],
           ['MINUS..PLUS|press|-|all', 'MINUS..PLUS|press|SHIFT|all'], '#444444', 9.4, 11)
    # arrows
    ay = y2 + 96
    ax = rx + 50
    for n, dx, dy in (('UP', 0, 0), ('LEFT', -48, 33), ('RIGHT', 48, 33), ('DOWN', 0, 66)):
        s.rect(ax + dx, ay + dy, 46, 29, '#ffffff', '#333333', 1.1, 4)
        s.text(ax + dx + 23, ay + dy + 18.5, n, 8.6, True, '#111', 'middle')
    s.lines(rx + 152, ay - 12, 188, [
        (None, 'L / R: track bank; U / D: octave (STEP, NOTE keys)'),
        ('MATRIX', 'L / R steps, U / D tracks'),
        ('CLIP', 'UP / DOWN: pattern bank'),
        ('NAVIGATE', 'L / R patterns, U / D slots'),
        ('SHIFT', 'first / last, add bank; keys U / D: root'),
        ('BROWSER', 'sample machine: L folder up (top: presets), R samples / open'),
    ], 9.4)
    claim('arrows', ['UP..RIGHT|press|-|all', 'UP..RIGHT|press|SHIFT|all', 'LEFT|press|browser|all', 'RIGHT|press|browser|all'])
    # jog
    jy = ay + 124
    s.circle(rx + 62, jy + 62, 58, '#f3f3f3', '#333333', 1.6)
    s.circle(rx + 62, jy + 62, 22, '#ffffff', '#333333', 1.2)
    s.text(rx + 62, jy + 66, 'PUSH', 9, True, '#111', 'middle')
    s.text(rx + 62, jy + 24, 'JOG', 11, True, '#111', 'middle')
    s.lines(rx + 130, jy - 8, 210, [
        (None, 'turn: select track; MENU: the list; after a screen touch: that value'),
        ('HOLD', 'TAP: tempo; steps: micro-timing; a pattern (CLIP, NAVIGATE): colour'),
        ('BROWSER', 'presets (SHIFT: category); sample machine: files, heard'),
        (None, 'PUSH: MENU confirm; ends the value the jog edits'),
        ('BROWSER', 'PUSH: load the preset; samples: open folder / assign file'),
        ('SHIFT', 'EDIT page open, PUSH: run the edit'),
    ], 9.4)
    claim('jog', ['JOG|turn|-|all', 'JOG|turn|hold step|all', 'JOG|turn|hold pattern|CLIP,NAVIGATE', 'JOG|turn|browser|all',
                  'JOGPUSH|press|-|all', 'JOGPUSH|press|browser|all', 'JOGPUSH|press|SAMPLE EDIT page|all'])
    # crossfader
    cy = jy + 142
    s.rect(rx, cy, 340, 24, '#f3f3f3', '#333333', 1.2, 12)
    s.rect(rx + 152, cy - 6, 36, 36, '#ffffff', '#333333', 1.2, 4)
    s.text(rx, cy + 48, 'CROSSFADER: scene A to B, and the tracks on A / B', 11, True)
    claim('crossfader', ['CROSSFADER|position|-|all'])

    footer(s, 'KERN STEP. Schematic panel, positions approximate (laid out as kern-vsurface). Generated by docs/tools/cheatsheet.py '
              'from the control map (docs/cheatsheet/bindings.txt). [A61-A63]: labels the panel photo still has to confirm.')
    return s


# ---------------------------------------------------------------- page 2: pads per mode

PAL = {'step': '#cfe0f5', 'key': '#f6e2bf', 'track': '#d8ecd4', 'pat': '#cfe0f5', 'kill': '#f4c9c9', 'loop': '#e2d5f0',
       'fx': '#f8dcae', 'xy': '#d4ecec', 'jam': '#f1a7a7', 'dark': '#eeeeee', 'chain': '#e2d5f0', 'menu': '#e6e6e6',
       'vel': '#f6e2bf', 'gen': '#cde8d0', 'rs': '#f1a7a7', 'throw': '#cde6f4',
       'viz': '#d9d2f2'}
FX = ['LP', 'HP', 'HPRIS', 'ECHO', 'FREEZ', 'WASH', 'MUTE', 'TAPE', 'BASS', 'PUMP', 'CRUSH', 'NOISE', 'GATE', 'BUILD']


def grid(s, x, y, cell, cells, title, items, keys, notes_w=None):
    """cells: 8x8 list of (colour key, label). Draws the grid, the title above, the gestures below."""
    col_w = 36  # allow two lines and labels such as THROW without crowding adjacent pads
    s.text(x, y - 8, title, 13, True)
    for r in range(8):
        for c in range(8):
            col, lab = cells[r][c]
            s.rect(x + c * col_w, y + r * cell, col_w - 3, cell - 3, PAL[col], '#8a96a3', 0.7, 3)
            if lab:
                parts = lab.split('\n')
                for i, p in enumerate(parts):
                    yy = y + r * cell + (cell - 3) / 2 + 3 + (i - (len(parts) - 1) / 2) * 8
                    if text_w(p, 7) > col_w - 4:
                        OVERFLOW.append(f'{title} pad label {p}')
                    s.text(x + c * col_w + (col_w - 3) / 2, yy - 1, p, 7, False, '#222', 'middle')
    end = s.lines(x, y + 8 * cell, notes_w or 8 * cell + 20, items, 9.4)
    following = next((row for row in PAD_ROWS if row > y), H)
    if end > following - 28:
        OVERFLOW.append(f'{title} ends at {end:.0f}, limit {following - 28}')
    claim(title, keys)


def fill(col, lab=''):
    return [[(col, lab) for _ in range(8)] for _ in range(8)]


PAD_ROWS = (98, 366, 708)


def page_pads():
    s = Svg()
    header(s, 'The pads, mode by mode', 'row 1 is the top row. Modes: tap the button (hold = peek).', 2)
    cell = 23
    gx = [24, 370, 716, 1062]
    gy = PAD_ROWS
    W8 = 326

    # STEP SEQ
    c = [[('step' if r < 4 else 'key', str(r * 8 + cc + 1) if r < 4 else '') for cc in range(8)] for r in range(8)]
    c[4][0] = ('key', 'keys')
    grid(s, gx[0], gy[0], cell, c, 'STEP SEQ', [
        (None, 'rows 1-4: steps 1-32 (LAUNCH 2: 33-64); tap = trig, hold = target'),
        ('HOLD', 'step + key: its note; + Q-Link: lock; + jog: micro'),
        ('DELETE', 'clear step; + key while recording: erase'),
        ('COPY', 'step, then destinations; SELECT: hold, no toggle'),
    ], ['PAD1..PAD32|press|-|STEP', 'PAD1..PAD32|press|DELETE|STEP', 'PAD1..PAD32|press|COPY|STEP',
        'PAD1..PAD32|press|SELECT|STEP', 'PAD33..PAD64|press|-|STEP', 'PAD33..PAD64|press|hold step|STEP',
        'PAD33..PAD64|press|DELETE|STEP'], W8)

    # MATRIX
    c = [[('track', f'T{r + 1}' if cc == 0 else '') for cc in range(8)] for r in range(8)]
    grid(s, gx[1], gy[0], cell, c, 'MATRIX', [
        (None, 'a row a track (UP / DOWN: bank), a column a step (LEFT / RIGHT: 8 more)'),
        ('HOLD', 'LAUNCH 1 / 2 + pad: that track\'s length'),
        ('DELETE', 'clear; COPY: step to any track; SELECT: hold, no toggle'),
    ], ['PAD1..PAD64|press|-|MATRIX', 'PAD1..PAD64|press|DELETE|MATRIX', 'PAD1..PAD64|press|COPY|MATRIX',
        'PAD1..PAD64|press|SELECT|MATRIX'], W8)

    # NOTE keys
    c = fill('key')
    c[7][0] = ('key', 'root')
    grid(s, gx[2], gy[0], cell, c, 'NOTE: KEYS', [
        (None, 'in scale, rows a fourth apart, root lit; UP / DOWN octave'),
        ('NOTE', 'LAUNCH 1: note repeat; LAUNCH 2: its rate'),
        ('HOLD', 'steps on screen + key: their note'),
        ('DELETE', '+ key while recording: erase that note'),
    ], ['PAD1..PAD64|press|-|NOTE', 'PAD1..PAD64|press|hold step|NOTE', 'PAD1..PAD64|press|DELETE|NOTE'], W8)

    # NOTE drums
    vel = [127, 111, 95, 79, 64, 48, 32, 16]
    c = [[('vel', (f'T{cc + 1}\n' if r == 0 else '') + str(vel[r])) for cc in range(8)] for r in range(8)]
    grid(s, gx[3], gy[0], cell, c, 'NOTE: DRUMS', [
        (None, 'a column a track of the bank, the row is the velocity'),
        ('NOTE', 'LAYOUT on Q8 of the note page (hold NOTE or SHIFT + NOTE)'),
        (None, 'REC records each hit into its own track'),
    ], ['PAD1..PAD64|press|drum layout|NOTE'], W8)

    # CLIP
    c = fill('dark')
    for r in range(8):
        c[r][0] = ('pat', f'A{r + 1}')
        c[r][1] = ('pat', f'B{r + 1}')
    for i, n in enumerate(['KILL\nLOW', 'KILL\nMID', 'KILL\nHIGH']):
        c[0][2 + i] = ('kill', n)
    for i, n in enumerate(['LOOP\n1', 'LOOP\n2', 'LOOP\n4', 'LOOP\n8']):
        c[1][2 + i] = ('loop', n)
    for r in range(7):
        c[r][6] = ('fx', FX[r])
        c[r][7] = ('fx', FX[7 + r])
    c[2][2] = ('gen', 'MUT')
    c[2][3] = ('gen', 'GEN')
    c[2][4] = ('loop', 'LOCK')
    c[2][5] = ('loop', 'LIVE\nRND')
    c[4][2] = ('loop', 'EUC')
    c[0][5] = ('throw', 'THROW')
    grid(s, gx[0], gy[1], cell, c, 'CLIP (live layout)', [
        (None, 'Cols 1-2 queue patterns. UP / DOWN bank. SHIFT plays now.'),
        ('DELETE', 'twice clears. COPY copies. SELECT holds for colour and kit.'),
        (None, 'kills, loops, effects: held = on; SHIFT: latch'),
        (None, 'Track + pattern plays one clip. REC stays on the shown pattern.'),
        (None, 'pattern held + Q2 FOLLOW action, Q3 AFTER bars (selected track)'),
        (None, 'THROW: the selected track into the delay while held'),
        (None, 'Hold FX for Q1 depth and Q2 time.'),
        (None, 'MUT / GEN: candidate (SHIFT: all); push keeps, UNDO reverts'),
        (None, 'LOCK: stash the sound in scene 8, again: swap (DELETE: empty). LIVE RND: the track plays N steps at random (SHIFT: all; held + Q1: N)'),
        (None, 'EUC + Q1 hits, Q2 rotate, Q3 steps. Release writes, SHIFT adds.'),
    ], ['PAD21|press|-|CLIP,MASTER', 'PAD21|press|DELETE|CLIP,MASTER', 'PAD22|press|-|CLIP,MASTER', 'PAD22|press|SHIFT|CLIP,MASTER',
        'PAD35|press|-|CLIP,MASTER', 'PAD35|press|SHIFT|CLIP,MASTER', 'PAD19|press|-|CLIP,MASTER', 'PAD19|press|SHIFT|CLIP,MASTER', 'PAD19..PAD20|press|DELETE|CLIP,MASTER',
        'PAD20|press|-|CLIP,MASTER', 'PAD20|press|SHIFT|CLIP,MASTER', 'Q1..Q8|turn|hold MUTATE / GEN|CLIP,MASTER',
        'Q1..Q2|turn|hold effect|CLIP,MASTER', 'Q1|turn|hold pattern|CLIP,NAVIGATE', 'Q2..Q3|turn|hold pattern|CLIP,NAVIGATE',
        'PAD1..PAD64 cols03|press|hold track|CLIP',
        'PAD1..PAD64 cols03|press|-|CLIP', 'PAD1..PAD64 cols03|press|SHIFT|CLIP', 'PAD1..PAD64 cols03|press|DELETE|CLIP',
        'PAD1..PAD64 cols03|press|COPY|CLIP', 'PAD1..PAD64 cols03|press|SELECT|CLIP', 'PAD3..PAD5|press|-|CLIP,MASTER',
        'PAD3..PAD5|press|SHIFT|CLIP,MASTER', 'PAD6|press|-|CLIP,MASTER', 'PAD11..PAD14|press|-|CLIP,MASTER', 'PAD7..PAD56 colsC0|press|-|CLIP,MASTER',
        'PAD7..PAD56 colsC0|press|SHIFT|CLIP,MASTER'], W8)

    # MASTER (WM10: CLIP's live shape; columns 1-2: JAM REC)
    c = fill('dark')
    c[0][0] = ('jam', 'JAM\nREC')
    for i, n in enumerate(['KILL\nLOW', 'KILL\nMID', 'KILL\nHIGH']):
        c[0][2 + i] = ('kill', n)
    for i, n in enumerate(['LOOP\n1', 'LOOP\n2', 'LOOP\n4', 'LOOP\n8']):
        c[1][2 + i] = ('loop', n)
    for r in range(7):
        c[r][6] = ('fx', FX[r])
        c[r][7] = ('fx', FX[7 + r])
    c[2][2] = ('gen', 'MUT')
    c[2][3] = ('gen', 'GEN')
    c[2][4] = ('loop', 'LOCK')
    c[2][5] = ('loop', 'LIVE\nRND')
    c[4][2] = ('loop', 'EUC')
    c[0][5] = ('throw', 'THROW')
    c[7][0] = ('viz', 'VIZ')
    c[7][1] = ('gen', 'GEN\nSONG')
    c[3][2] = ('jam', 'LOOP\nIN')
    c[3][3] = ('gen', 'LOOP\nUNDO')
    c[3][4] = ('throw', 'LOOP\nMUTE')
    grid(s, gx[1], gy[1], cell, c, 'MASTER', [
        (None, 'the same pads as CLIP\'s columns 3-8; held = on; SHIFT: latch'),
        (None, 'Hold effect + Q1 DEPTH, Q2 TIME. Tap to release a latch.'),
        (None, 'JAM REC: record the set to the card; SHIFT: stop'),
        (None, 'VIZ shows master out. Jog changes view, any pad exits.'),
        (None, 'RESAMPLE page: MUT = RESAMPLE, GEN = drop'),
        (None, 'LOOP IN (row 4): record the input, play, overdub a layer; SHIFT: export a cycle; DELETE: clear'),
        (None, 'LOOP UNDO removes a layer, SHIFT restores. MUTE keeps time.'),
        (None, 'GEN SONG: a generated song on the pads (part x section), SHAPE / HARMONY on the Q-Links; push keeps; UNDO reverts'),
        (None, 'XY: SHIFT + NAVIGATE (XYFX)'),
    ], ['PAD27|press|-|MASTER', 'PAD27|press|DELETE|MASTER', 'PAD27|press|SHIFT|MASTER', 'PAD28|press|-|MASTER',
        'PAD28|press|SHIFT|MASTER', 'PAD29|press|-|MASTER','PAD19|press|RESAMPLE page|MASTER', 'PAD20|press|RESAMPLE page|MASTER',
        'PAD1|press|-|MASTER', 'PAD1|press|SHIFT|MASTER', 'PAD57|press|-|MASTER',
        'PAD1..PAD64|press|visualizer|all', 'JOG|turn|visualizer|all',
        'PAD58|press|-|MASTER', 'PAD1..PAD64|press|GEN panel|all', 'LAUNCH1..LAUNCH8|press|GEN panel|all',
        'KNOBS|press|GEN panel|all'], W8)

    # NAVIGATE
    c = fill('dark')
    for r in range(4):
        for cc in range(8):
            c[r][cc] = ('chain', str(r * 8 + cc + 1))
    for cc in range(8):
        c[4][cc] = ('pat', f'A{cc + 1}')
        c[5][cc] = ('pat', f'B{cc + 1}')
    c[7][0] = ('chain', 'CHAIN\nON')
    grid(s, gx[2], gy[1], cell, c, 'NAVIGATE (chain)', [
        (None, 'rows 1-4: slots (UP 1-32, DOWN 33-64), tap = jump'),
        (None, 'rows 5-6: patterns (LEFT / RIGHT: bank), tap = queue'),
        ('HOLD', 'NAVIGATE or COPY + pattern: append at the end'),
        ('HOLD', 'a slot + pattern: put it there (empty: the end)'),
        ('HOLD', 'a slot + COPY + pattern: insert; + Q-Links: section'),
        ('EDIT', '+ slot: capture its section'),
        ('DELETE', '+ slot: remove; + CHAIN ON twice: clear the song'),
    ], ['PAD33..PAD48|press|COPY|NAVIGATE', 'PAD33..PAD48|press|hold chain slot|NAVIGATE', 'PAD1..PAD32|press|EDIT|NAVIGATE', 'Q1..Q8|turn|hold chain slot|NAVIGATE', 'PAD1..PAD64|press|-|NAVIGATE', 'PAD1..PAD64|press|SHIFT|NAVIGATE', 'PAD1..PAD64|press|DELETE|NAVIGATE'], W8)

    # XYFX
    c = fill('xy')
    c[3][3] = ('xy', 'X ->')
    c[0][0] = ('xy', 'Y\nhigh')
    grid(s, gx[3], gy[1], cell, c, 'XYFX (SHIFT + NAVIGATE)', [
        (None, 'X filter, Y delay. LEFT / RIGHT selects a layout.'),
        (None, 'Tap latches, hold plays. SHIFT + KNOBS learns X, Y, done.'),
    ], ['PAD1..PAD64|press|-|XYFX'], W8)

    # MIXER
    c = [[('track', f'T{cc + 1}' if r == 0 else '') for cc in range(8)] for r in range(8)]
    grid(s, gx[0], gy[2], cell, c, 'MIXER', [
        (None, 'a column a track, a fader of the page: top = full'),
        (None, 'KNOBS cycles LEVEL, PAN, SEND A-D and GROUP.'),
        ('SHIFT', 'row 1 recalls mute state 1-8; EDIT: store; DELETE: clear'),
    ], ['PAD1..PAD64|press|-|MIXER', 'PAD1..PAD8|press|SHIFT|MIXER', 'PAD1..PAD8|press|EDIT|MIXER', 'PAD1..PAD8|press|DELETE|MIXER'], W8)

    # MENU
    c = fill('menu')
    for i, n in enumerate(['PROJ', '', 'SET-\nTINGS', 'AKAI\nMPC', 'SET\nLIST', 'DEMO', 'RECOV', 'NEW']):
        c[0][i] = ('menu' if n else 'dark', n)
    c[1][0] = ('menu', 'proj\n1')
    c[7] = [('menu', n) for n in ['TRACK', 'SOUND', 'SAMPL', 'SONG', 'MSTR', 'PERF', 'REC', 'PROJ']]
    grid(s, gx[1], gy[2], cell, c, 'MENU', [
        (None, 'Top row: pages. Row 8: FIND. SET LIST Q1: ending.'),
        (None, 'Two taps on a project or set entry load it.'),
        (None, 'Confirm MPC and RECOVER. NEW and DEMO ask if edited.'),
        (None, 'SETTINGS: row 2 selects sections. FIND: two taps go.'),
        ('COPY', '+ project adds it. DELETE + set entry removes it.'),
        ('EDIT', '+ project: saves. Push opens. SHIFT + push: Stage Edits.'),
    ], ['PAD1..PAD64|press|-|MENU', 'PAD1..PAD64|press|COPY|MENU', 'PAD1..PAD64|press|DELETE|MENU',
        'PAD9..PAD56|press|EDIT|MENU'], W8)

    x = gx[3]
    s.text(x, 605, 'Every mode', 13, True)
    end = s.lines(x, 609, W8, [
        ('HOLD', 'LAUNCH 4/5 or ASSIGN A/B + pad 1-8 recalls a scene. SHIFT recalls now.'),
        (None, 'Dim means content, bright plays, pulse queues, fast flash records or warns. Red marks REC and DELETE.'),
        (None, 'Held pads keep their action until release. Firm hits send 127 except velocity rows [A75].'),
    ], 9.4)
    if end > gy[2] - 28:
        OVERFLOW.append(f'Every mode ends at {end:.0f}')
    y = gy[2] - 8
    s.text(gx[2], y, 'The grammar (every mode)', 16, True)
    y += 6
    for a, b in GESTURES:
        s.text(gx[2], y + 16, a, 11, True)
        yy = s.lines(gx[2] + 240, y + 2, 410, [(None, b)], 11)
        y = max(y + 18, yy) + 2
    if y > H - 28:
        OVERFLOW.append(f'gestures end at {y:.0f}, limit {H - 28}')
    footer(s, 'KERN STEP. Generated by docs/tools/cheatsheet.py from the control map (docs/cheatsheet/bindings.txt).')
    return s


# ---------------------------------------------------------------- page 3: Q-Link pages, gestures

QPAGES = [
    ('Track banks (KNOBS steps through; hold KNOBS + touch n)', [
        'SOUND: the machine\'s 8 main parameters', 'FILTER / AMP', 'FX / SENDS',
        'TRIG: the selected track\'s step fields; with steps held: NOTE VEL LENGTH MICRO COND PROB RTRG-RATE RTRG-COUNT, '
        'KNOBS again: SLIDE ACCENT RAMP; then INSERT 1 / 2 (right)']),
    ('MASTER (and XYFX)', ['bank 1, played: VOLUME FILTER ENERGY TRANSPOSE SWING LOW MID HIGH; '
                           'SHIFT + turn TRANSPOSE: FREE / IN KEY (degrees, chords from the key) / CLOSE (chords voiced close)',
                           'bank 2 (KNOBS), set-up: COMP WARMTH DLY-TIME DLY-FDBK REV-SIZE REV-TONE LOOP-MIX FX-GLIDE; '
                           'banks 3-8: the effect slots (right); then GROUPS (Q1-Q4 faders, touch Q5-Q8 mutes), GROUP INS 1-2']),
    ('MIXER', ['a knob a track of the bank; KNOBS: LEVEL, PAN, SEND A, SEND B, SEND C, SEND D, GROUP (none, G1-G4)']),
    ('PERFORM (hold KNOBS + touch Q8; KNOBS: back)', ['MACRO 1-8. Outside custom XY, SHIFT + KNOBS: the last touched '
                                                      'macro learns the next 4 knobs turned']),
    ('Note page (hold NOTE; SHIFT + NOTE or STEP SEQ: latched)', ['SCALE ROOT (the project key) OCTAVE VELOCITY PRESSURE SPEED PLAY LAYOUT (KEYS DRUMS CHORDS)',
                                                                  'SHIFT + STEP SEQ: Q5 = BARS (1 2 4 8 16, sets steps and speed)']),
    ('Tempo page (SHIFT + TAP TEMPO)', ['CLICK-LEVEL SOUND COUNT-IN CLICK TEMPO MIDI-CLOCK CLICK-OUT TEMPO-GLIDE',
                                        'hold TAP TEMPO: Q1 = tempo, Q2 RAMP-TO, Q3 BARS, Q4 VARISPEED, Q5 METER (beats), Q6 BEAT (4 8 16); jog PUSH starts / stops the ramp']),
    ('MOD page (SHIFT + MIXER)', ['MOD 1 (the FX bank\'s LFO): SHAPE FREE RETRIG RATE (Hz when FREE); MOD 2: SHAPE RATE DEPTH DEST; '
                                  'SHIFT + Q5: MOD 2 RETRIG, SHIFT + Q6: MOD 2 FREE']),
    ('EUCLID / LIVE RND pad held, COPY RANGE made (CLIP, MASTER, STEP)', ['EUCLID: HITS ROTATE STEPS; LIVE RND: N; COPY RANGE (COPY + a step held + a second step): TRANSPOSE NUDGE']),
    ('Record page (SHIFT + REC)', ['QUANTIZE COUNT-IN REC-MODE RECORD-TO LENGTH MOTION-RES SWING-GRID SWING (track)']),
    ('Arp page (hold ARP; SHIFT + ARP: latched)', ['MODE RATE OCTAVES GATE LATCH']),
    ('MUTATE / GEN pad held (CLIP, MASTER)', ['AMOUNT (GEN: DENSITY) EVOLVE KIND TRACK-ROLE ... Q8: the candidate, PUSH keeps']),
    ('Effect pad held (CLIP, MASTER)', ['DEPTH (how much of it) TIME (ride in: AUTO = FX GLIDE ... 4 BARS; '
                                        'TAPE STOP: how long it takes to stop)']),
    ('RESAMPLE page (SHIFT + MASTER)', ['SOURCE LENGTH START INPUT LOOP-LEN MONITOR LOOP-LEVEL Q8: TAKE (or the LOOPER)']),
    ('SAMPLE EDIT page (SHIFT + EDIT)', ['EDIT (TRIM NORMALISE REVERSE FADE IN/OUT CHOP FIND BPM) AMOUNT CHOP-BY ... RESULT; '
                                         'jog PUSH runs it on the selected track\'s sample, UNDO takes it back']),
    ('Held pattern (CLIP, NAVIGATE) / held chain slot (NAVIGATE)', ['pattern: Q1 = the kit of its bank; slot: pattern pad = put it there, Q-Links = its song section']),
]

GESTURES = [
    ('Hold a target + turn a Q-Link', 'edit it: steps = parameter locks, track button = that track, scene = the scene'),
    ('Tap a mode button / hold it', 'latch the mode / peek while held'),
    ('SHIFT + button', 'the secondary function; the screen lists them while SHIFT is held'),
    ('Hold DELETE + target', 'clear it (pad flashes red, undoable). Track, pattern, chain: press twice. DELETE or COPY + what can\'t be cleared or copied: nothing'),
    ('Hold COPY + source + destinations', 'copy steps, tracks, patterns; more destinations while held'),
    ('Hold SELECT + target', 'select or hold without toggling, sounding or launching'),
    ('EDIT', 'tap: editor on the screen; hold + target: its settings'),
    ('Touch a Q-Link', 'show its value; SHIFT + touch and let go: the saved value'),
    ('Rename a track', 'EDIT + track button, tap the name on SOUND; or long press a name on MIXER or a lane'),
    ('Recording (REC)', 'keys and pads record; Q-Links turned record locks; MASTER and PERFORM moves record lanes'),
]

LIVE = [
    ('Mute / unmute', 'assign row (MUTE function), at the launch line'),
    ('Clear all mutes / solos', 'DELETE + MUTE / SOLO'),
    ('Next pattern', 'CLIP: tap a pattern pad (queued); SHIFT: now'),
    ('Stop every track', 'STOP ALL; again: cancel'),
    ('Panic, keep playing', 'SHIFT + STOP ALL'),
    ('Panic, stop', 'STOP twice, or SHIFT + STOP'),
    ('Scene morph', 'crossfader; LAUNCH 4 / 5: snap to A / B at the line'),
    ('Crossfade tracks', 'hold ASSIGN A / B + a track button: the track on side A / B; the fader crossfades them'),
    ('Cue a track', 'SHIFT + SOLO: SOLO sets the cue (outputs 3/4, SETTINGS: CUE OUT); the track button toggles'),
    ('Fill / beat repeat', 'LAUNCH 3 / LAUNCH 6-8 (held)'),
    ('Effects, kills, loops', 'CLIP columns 3-8, the same pads on MASTER'),
    ('Throw into the delay', 'CLIP / MASTER row 1 pad 6, held (the selected track)'),
    ('Reset all perform overlays', 'hold DELETE + MASTER (SHIFT too: now)'),
    ('Tempo', 'hold TAP TEMPO + jog'),
    ('Launch quantize', 'SHIFT + track button (printed value)'),
    ('Next song (set list)', 'SHIFT + MENU'),
    ('Record the set', 'MASTER pad 1 (JAM REC); SHIFT + pad 1: stop'),
    ('Loop the input', 'MASTER pad 27: record, play, overdub; pad 28: undo; pad 29: mute'),
    ('Visualizer', 'MASTER pad 57 (row 8, column 1); jog: kind; any pad: back'),
    ('Generate a song', 'MASTER pad 58 (GEN SONG): any pad generates, LAUNCH 8 again; jog push keeps, UNDO reverts'),
]


def sim_keys():
    """The desktop simulator's keyboard legend, read from kern/vsurface/panel.cpp shortcuts()."""
    import re
    src = open(os.path.join(ROOT, 'kern', 'vsurface', 'panel.cpp'), encoding='utf-8').read()
    body = src[src.index('shortcuts(bool pad_keys)'):]
    body = body[:body.index('return pad_keys')]
    common = body[:body.index('static const std::vector<Shortcut> off')]
    off = body[body.index('static const std::vector<Shortcut> off'):body.index('static const std::vector<Shortcut> on')]
    pair = re.compile(r'\{"((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)"\}')
    return pair.findall(common) + pair.findall(off)


def page_pages():
    s = Svg()
    header(s, 'Q-Link pages and live moves', 'Knob banks, performance shortcuts and simulator keys.', 3)
    y = 96
    s.text(20, y, 'Q-Link pages', 16, True)
    y += 4
    for title, rows in QPAGES:
        s.text(20, y + 18, title, 11.5, True)
        y += 18
        for row in rows:
            y = s.lines(34, y + 1, 630, [(None, row)], 11)
        y += 5
    if y > H - 28:
        OVERFLOW.append(f'Q-Link pages end at {y:.0f}, limit {H - 28}')
    x = 720
    y = 96
    s.text(x, y, 'Live: where it is', 16, True)
    y += 6
    for a, b in LIVE:
        s.text(x, y + 13, a, 10.5, True)
        yy = s.lines(x + 200, y, 460, [(None, b)], 10.5)
        y = max(y + 14, yy) + 1
    y += 22
    s.text(x, y, 'Preset browser (SHIFT + LOAD)', 16, True)
    y = s.lines(x, y + 6, 660, [
        (None, 'jog: load each preset it lands on (SHIFT: category); while the track is heard: cursor only, PUSH loads'),
        (None, 'LOAD: load the cursor\'s preset and close; SAVE: save the sound as a user preset'),
        (None, 'a mode button: cancel, the sound as it was. - / + outside it: previous / next preset'),
        (None, 'pads: the machine browser, row 1 FAV, RECENT, categories; rows 2-8 machines (SHIFT + tap: star)'),
    ], 11)
    claim('preset browser', ['PAD1..PAD64|press|browser|all'])
    y += 24
    s.text(x, y, 'Effect slots (25 §5)', 16, True)
    y = s.lines(x, y + 6, 660, [
        (None, 'SOUND, KNOBS past TRIG: INSERT 1, INSERT 2. Q1 TYPE (fully left: OFF), Q2-Q7 the effect, Q8 MIX'),
        (None, 'MASTER, KNOBS past bank 2: RETURN A-D, MASTER FX 1-2. Q1 TYPE (A-C fully left: STOCK, the mix\'s own), '
               'Q2-Q6 the effect, Q7 FEED to the next return (D, MASTER FX: the 6th), Q8 LEVEL / MIX'),
        (None, 'MASTER 2\'s DLY and REV knobs turn a type on return A / B where one is set'),
        (None, 'Past MASTER FX 2 (25 §10): GROUPS, Q1-Q4 the faders of G1-G4, Q5-Q8 the mutes (a touch toggles); '
               'GROUP INS 1-2: the inserts of the selected track\'s group'),
        ('HOLD', 'Q1 on a slot bank: the pads pick the type, rows 1-7 DELAY REVERB MOD DRIVE FILTER DYNAMICS SPECIAL; '
                 'row 8: pad 1 BYPASS, pads 2-7 presets (white: yours), pad 8 OFF'),
        ('HOLD', 'Q1 on a slot bank: jog or - / + step the type\'s presets (factory, then yours); SAVE keeps the effect as '
                 'a user preset ("<TYPE> n", to Presets/FX on the card); DELETE + a white pad moves it to the Trash'),
    ], 11)
    claim('effect slots', ['PAD1..PAD64|press|hold Q1 on an FX bank|all', 'SAVE|press|hold Q1 on an FX bank|all',
                           'JOG|turn|hold Q1 on an FX bank|all', 'MINUS..PLUS|press|hold Q1 on an FX bank|all'])
    y += 24
    s.text(x, y, 'Desktop simulator keys', 16, True)
    s.text(x + text_w('Desktop simulator keys ', 16, True), y, '(kern-vsurface; ` turns the letter rows into pads)', 10.5,
           False, '#555555')
    keys = sim_keys()
    half = (len(keys) + 1) // 2
    for col, chunk in enumerate((keys[:half], keys[half:])):
        yy = y + 6
        for k, what in chunk:
            k = k.replace('\\\\', '\\')
            s.text(x + col * 335, yy + 14, k, 10, True)
            yy = s.lines(x + col * 335 + 82, yy, 245, [(None, what)], 10)
        if yy > H - 28:
            OVERFLOW.append(f'desktop keys end at {yy:.0f}, limit {H - 28}')
    footer(s, 'KERN STEP. Generated by docs/tools/cheatsheet.py; Q-Link names from personalities/step/oled_pages.cpp and '
              'core/params.cpp, simulator keys from kern/vsurface/panel.cpp.')
    return s


# ---------------------------------------------------------------- main

def check(keys):
    problems = []
    for k in keys:
        if k not in SHOWN and k not in IGNORED:
            problems.append(f'NOT SHOWN  {k}   ({keys[k][4]}: {keys[k][5]})')
    for k, where in SHOWN.items():
        if k not in keys:
            problems.append(f'STALE      {k}   (claimed by {", ".join(where)})')
    for k in IGNORED:
        if k not in keys:
            problems.append(f'STALE      {k}   (in IGNORED)')
    return problems


GROUPS = [
    ('Transport, tempo, edit buttons', ('PLAY', 'STOP', 'REC', 'TAPTEMPO', 'UNDO', 'STOPALL', 'SHIFT', 'DELETE', 'COPY',
                                        'SELECT', 'EDIT', 'KNOBS', 'MENU', 'LOAD', 'SAVE', 'ARP', 'SCREENSTEP')),
    ('Mode buttons', ('MASTER', 'MIXER', 'STEPSEQ', 'MATRIX', 'NOTE', 'CLIP', 'LAUNCHMODE', 'NAVIGATE', 'MENU..STEPSEQ')),
    ('Track rows and assign functions', ('TRACK', 'ASSIGNROW', 'MUTE')),
    ('Launch column, ASSIGN A / B, - / +', ('LAUNCH', 'ASSIGNA', 'MINUS', 'DELETE|press|hold scene')),
    ('Arrows, jog, crossfader', ('UP', 'LEFT', 'JOG', 'CROSSFADER')),
    ('Pads', ('PAD',)),
    ('Q-Links', ('Q1',)),
]


def markdown(keys):
    """docs/cheatsheet/bindings.md: the whole control map as tables, grouped by control."""
    done, out = set(), ['# KERN STEP control map', '',
                        'Every binding of `kern/personalities/step/bindings.cpp`, generated by `docs/tools/cheatsheet.py` from '
                        '[bindings.txt](bindings.txt). Do not edit; the printable sheet is '
                        '[kern-cheatsheet.pdf](kern-cheatsheet.pdf). Lookup order when several holds are down: DELETE, COPY, '
                        'SELECT, EDIT, KNOBS, LAUNCH 1 / 2, a scene, TAP, NOTE, ARP, a pattern, the drum layout, steps, a track, '
                        'a beat repeat, the preset browser, SHIFT, then the plain binding: a held modifier with no binding of '
                        'its own falls through to the next. Except DELETE and COPY: with either held, a pad, launch button, '
                        'track button, assign function, ASSIGN A / B or - / + without a DELETE or COPY binding does nothing.', '']
    for title, prefixes in GROUPS:
        rows = [k for k in keys if k not in done and any(k.startswith(p) for p in prefixes)]
        if not rows:
            continue
        out += ['## ' + title, '', '| Controls | Trigger | With | Modes | Does |', '|---|---|---|---|---|']
        for k in rows:
            c, t, m, md, act, label = keys[k]
            out.append(f'| {c} | {t} | {m if m != "-" else ""} | {md} | {label.replace("|", "/")} |')
            done.add(k)
        out.append('')
    rest = [k for k in keys if k not in done]
    if rest:
        out += ['## Other', '', '| Controls | Trigger | With | Modes | Does |', '|---|---|---|---|---|']
        out += [f'| {keys[k][0]} | {keys[k][1]} | {keys[k][2]} | {keys[k][3]} | {keys[k][5]} |' for k in rest]
        out.append('')
    return '\n'.join(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--check', action='store_true')
    mode.add_argument('--build', type=Path)
    args = parser.parse_args()
    keys = load_bindings()
    pages = [('kern-cheatsheet-1-panel.svg', page_panel()), ('kern-cheatsheet-2-pads.svg', page_pads()),
             ('kern-cheatsheet-3-pages.svg', page_pages())]
    problems = check(keys) + [f'OVERFLOW   {o}' for o in OVERFLOW]
    for p in problems:
        print(p)
    print(f'cheat sheet: {len(keys)} bindings, {len(SHOWN)} shown, {len(IGNORED)} left out on purpose, '
          f'{len(problems)} problems')
    if problems:
        return 1
    files = {'bindings.md': markdown(keys)}
    files.update((name, svg.render()) for name, svg in pages)
    svgs = [files[name] for name, _ in pages]
    font = os.path.relpath(os.path.join(ROOT, 'kern', 'ui', 'assets', 'fonts'), OUT).replace(os.sep, '/')
    page_html = ('<!DOCTYPE html>\n<html><head><meta charset="utf-8"><title>KERN STEP cheat sheet</title><style>\n'
                 f'@font-face {{ font-family: Inter; font-weight: 400; src: url("{font}/Inter-Medium.ttf"); }}\n'
                 f'@font-face {{ font-family: Inter; font-weight: 700; src: url("{font}/Inter-Bold.ttf"); }}\n'
                 '@page { size: A4 landscape; margin: 0; }\n'
                 'html, body { margin: 0; padding: 0; }\n'
                 '.page { width: 297mm; height: 210mm; page-break-after: always; overflow: hidden; }\n'
                 '.page:last-child { page-break-after: auto; }\n'
                 '.page svg { width: 297mm; height: 210mm; display: block; }\n'
                 '</style></head><body>\n'
                 + '\n'.join('<div class="page">' + b.split('?>')[-1] + '</div>' for b in svgs)
                 + '</body></html>\n')
    files['kern-cheatsheet.html'] = page_html
    source = Path(OUT)
    pdf = source / 'kern-cheatsheet.pdf'
    stamp = source / 'print.sha256'

    # Chromium includes timestamps in PDFs. Check the last successful print against
    # its actual inputs and bytes instead of comparing two separate print runs.
    def receipt(document):
        digest = hashlib.sha256(page_html.encode('utf-8'))
        for face in ('Inter-Medium.ttf', 'Inter-Bold.ttf'):
            digest.update((source / font / face).read_bytes())
        digest.update(document.read_bytes())
        return digest.hexdigest() + '\n'

    if args.check or args.build:
        for name, expected in files.items():
            path = source / name
            if not path.is_file() or path.read_text(encoding='utf-8') != expected:
                print('stale', name, '- run make -C kern cheatsheet')
                return 1
        if not pdf.is_file() or not stamp.is_file() or stamp.read_text() != receipt(pdf):
            print('missing or stale printable guide - run make -C kern cheatsheet')
            return 1
        if args.build:
            dest = args.build.resolve()
            dest.mkdir(parents=True, exist_ok=True)
            if dest == source.resolve():
                parser.error('choose a build directory outside the source guide')
            for name, content in files.items():
                if name.endswith('.html'):
                    relative = os.path.relpath(source / font, dest).replace(os.sep, '/')
                    content = content.replace(font + '/', relative + '/')
                (dest / name).write_bytes(content.encode('utf-8'))
            for path in (pdf, Path(DUMP)):
                shutil.copyfile(path, dest / path.name)
        return 0

    # Render alongside the original so the relative font URLs work. Never publish
    # a receipt for a failed print or overwrite the working PDF on browser failure.
    js = """const { chromium } = require('playwright');
    (async () => {
      const browser = await chromium.launch({executablePath: process.env.KERN_CHROMIUM || undefined});
      try {
        const page = await browser.newPage();
        await page.goto(process.argv[1]);
        await page.evaluate(async () => {
          for (const weight of [400, 700]) {
            if (!(await document.fonts.load(weight + ' 16px Inter')).length) throw Error('missing Inter');
          }
          await document.fonts.ready;
        });
        await page.pdf({path: process.argv[2], preferCSSPageSize: true, printBackground: true});
      } finally { await browser.close(); }
    })().catch(e => { console.error(e.message); process.exit(1); });"""
    with tempfile.NamedTemporaryFile(dir=source, suffix='.html', delete=False) as handle:
        preview = Path(handle.name)
        handle.write(page_html.encode('utf-8'))
    rendered = preview.with_suffix('.pdf')
    try:
        subprocess.run(['node', '-e', js, preview.as_uri(), str(rendered)], check=True, timeout=120)
        if not rendered.read_bytes().startswith(b'%PDF-'):
            raise ValueError('invalid print output')
        fingerprint = receipt(rendered)
        for name, content in files.items():
            (source / name).write_bytes(content.encode('utf-8'))
        rendered.replace(pdf)
        stamp.write_bytes(fingerprint.encode('ascii'))
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print('PDF generation failed. Install Node, Playwright and Chromium.', error)
        return 1
    finally:
        for path in (preview, rendered):
            if path.exists():
                path.unlink()
    print('wrote', pdf)
    return 0


if __name__ == '__main__':
    sys.exit(main())
