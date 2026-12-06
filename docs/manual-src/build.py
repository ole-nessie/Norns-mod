# Builds docs/manual.html: the template below plus generated SVG diagrams
# and the OLED screens rendered by the firmware's own drawing code.
import json, sys, html

HERE = sys.argv[1]
OUT = sys.argv[2]
screens = json.load(open(HERE + '/screens.json'))

# Function groups: colours chosen to read on the dark device body.
G = {
    'edit': '#6aa6ff',   # edit what is on the screen
    'nav': '#f0b44c',    # choose what is on the screen
    'sound': '#5ccf95',  # change or play the sound
    'master': '#ff6b6b', # master volume and panic
    'off': '#4a4d53',
}

def t(x, y, s, size=13, fill='#e9e9ea', weight=400, anchor='middle'):
    return (f'<text x="{x}" y="{y}" font-size="{size}" font-weight="{weight}" fill="{fill}" '
            f'text-anchor="{anchor}">{html.escape(s)}</text>')

def bsp_svg():
    W, H = 1200, 600
    o = [f'<svg viewBox="0 0 {W} {H}" role="img" aria-label="BeatStep Pro in Control Mode: '
         'what each encoder, number button and pad does in the drumbox" class="dev">']
    o.append('<rect x="8" y="8" width="1184" height="584" rx="20" fill="#1c1d20" stroke="#34363b" stroke-width="2"/>')
    # Left side of the unit: transport and mode buttons, unchanged by the drumbox.
    o.append('<g opacity=".55">')
    o.append('<circle cx="80" cy="92" r="34" fill="#2b2d31" stroke="#45474d" stroke-width="2"/>')
    o.append('<line x1="80" y1="92" x2="80" y2="64" stroke="#8a8d93" stroke-width="3" stroke-linecap="round"/>')
    for i in range(3):
        for j in range(2):
            o.append(f'<rect x="{40 + j * 44}" y="{160 + i * 40}" width="36" height="24" rx="5" fill="#2b2d31" stroke="#45474d"/>')
    for j in range(3):
        o.append(f'<rect x="{34 + j * 32}" y="{300}" width="26" height="26" rx="13" fill="#2b2d31" stroke="#45474d"/>')
    o.append('</g>')
    o.append('<rect x="40" y="380" width="80" height="34" rx="6" fill="#2b2d31" stroke="#e9e9ea" stroke-width="2"/>')
    o.append(t(80, 402, 'CNTRL/SEQ', 12, '#e9e9ea', 600))
    o.append(t(80, 436, 'Press for', 12, '#b9bbc0'))
    o.append(t(80, 452, 'Control Mode', 12, '#b9bbc0'))
    o.append(t(80, 520, 'Transport and', 11, '#8a8d93'))
    o.append(t(80, 535, 'sequencer keys', 11, '#8a8d93'))
    o.append(t(80, 550, 'work as usual', 11, '#8a8d93'))

    x0, pitch = 244, 112
    def cx(i): return x0 + pitch * (i + 0.5)
    rows = [
        # (number, label, detail, group)
        [(1, 'Slot 1', 'upper row', 'edit'), (2, 'Slot 2', 'upper row', 'edit'), (3, 'Slot 3', 'upper row', 'edit'),
         (4, 'Slot 4', 'upper row', 'edit'), (5, 'Machine', 'DRUMS: pad engine', 'sound'), (6, 'Kit', 'DRUMS: pad', 'sound'),
         (7, 'Volume', 'this channel', 'edit'), (8, 'Pan', 'this channel', 'edit')],
        [(9, 'Slot 5', 'lower row', 'edit'), (10, 'Slot 6', 'lower row', 'edit'), (11, 'Slot 7', 'lower row', 'edit'),
         (12, 'Slot 8', 'lower row', 'edit'), (13, 'Delay send', 'this channel', 'edit'), (14, 'Reverb send', 'this channel', 'edit'),
         (15, 'Tone', 'main sound knob', 'edit'), (16, 'Master vol', '0.5 dB a click', 'master')],
    ]
    o.append(t(232, 86, 'Encoders', 12, '#8a8d93', 400, 'end'))
    o.append(t(232, 101, '1–8', 12, '#8a8d93', 400, 'end'))
    o.append(t(232, 206, 'Encoders', 12, '#8a8d93', 400, 'end'))
    o.append(t(232, 221, '9–16', 12, '#8a8d93', 400, 'end'))
    for r, row in enumerate(rows):
        cy = 78 + r * 120
        for i, (n, label, detail, g) in enumerate(row):
            c = G[g]
            on = g != 'off'
            o.append(f'<circle cx="{cx(i)}" cy="{cy}" r="24" fill="#2b2d31" stroke="{c}" stroke-width="{3 if on else 2}"/>')
            o.append(f'<line x1="{cx(i)}" y1="{cy}" x2="{cx(i) + 12}" y2="{cy - 14}" stroke="{"#e9e9ea" if on else "#5c5f66"}" stroke-width="3" stroke-linecap="round"/>')
            o.append(t(cx(i) - 30, cy - 18, str(n), 11, '#8a8d93', 600, 'end'))
            o.append(t(cx(i), cy + 44, label, 14, c if on else '#6d7077', 700 if on else 400))
            if detail:
                o.append(t(cx(i), cy + 60, detail, 11.5, '#b9bbc0'))

    # Number buttons: one row of sixteen.
    by = 286
    o.append(t(232, by + 13, 'Number', 12, '#8a8d93', 400, 'end'))
    o.append(t(232, by + 28, 'buttons', 12, '#8a8d93', 400, 'end'))
    for j in range(16):
        x = x0 + 56 * j + 6
        g = 'nav' if j < 15 else 'master'
        o.append(f'<rect x="{x}" y="{by}" width="44" height="26" rx="5" fill="#2b2d31" stroke="{G[g]}" stroke-width="2"/>')
        o.append(t(x + 22, by + 18, str(j + 1), 12, '#e9e9ea', 600))
    o.append(f'<path d="M{x0 + 6} {by + 36} v8 H{x0 + 56 * 14 + 50} v-8" fill="none" stroke="{G["nav"]}" stroke-width="2"/>')
    o.append(t((x0 + 6 + x0 + 56 * 14 + 50) / 2, by + 62, 'Show channel 1–15 · with Mute, Solo or Copy held: act on it', 14, G['nav'], 700))
    o.append(t(x0 + 56 * 15 + 28, by + 62, 'Panic', 14, G['master'], 700))

    pads = [
        [('Delay', 'effect page', 'nav'), ('Reverb', 'effect page', 'nav'), ('Chorus', 'effect page', 'nav'),
         ('Drive', 'effect page', 'nav'), ('Mute', 'hold + button', 'sound'), ('Solo', 'hold + button', 'sound'),
         ('Save', 'hold 1 s', 'sound'), ('Master', 'vol · drum map', 'nav')],
        [('Page 1', 'machine', 'nav'), ('Page 2', 'machine · pad', 'nav'), ('Page 3', 'machine', 'nav'),
         ('Mix', 'vol · pan · sends', 'nav'), ('Copy', 'hold + button', 'sound'), ('Set ◀', 'previous set', 'nav'),
         ('Set ▶', 'next set', 'nav'), ('Audition', 'hold to play', 'sound')],
    ]
    o.append(t(232, 412, 'Pads,', 12, '#8a8d93', 400, 'end'))
    o.append(t(232, 427, 'top row', 12, '#8a8d93', 400, 'end'))
    o.append(t(232, 507, 'Pads,', 12, '#8a8d93', 400, 'end'))
    o.append(t(232, 522, 'bottom row', 12, '#8a8d93', 400, 'end'))
    for r, row in enumerate(pads):
        y = 378 + r * 98
        for i, (label, detail, g) in enumerate(row):
            x = cx(i) - 50
            on = g != 'off'
            fill = f'color-mix(in srgb, {G[g]} 20%, #1c1d20)' if on else '#232529'
            o.append(f'<rect x="{x}" y="{y}" width="100" height="84" rx="10" style="fill:{fill}" stroke="{G[g] if on else "#34363b"}" stroke-width="2"/>')
            if on:
                o.append(t(cx(i), y + 38, label, 15, '#ffffff', 700))
                o.append(t(cx(i), y + 58, detail, 11.5, '#d4d5d8'))
    o.append('</svg>')
    return '\n'.join(o)

def norns_svg():
    W, H = 720, 300
    o = [f'<svg viewBox="0 0 {W} {H}" role="img" aria-label="norns: the screen in the middle, K1 and E1 on the left, E2, E3, K2 and K3 on the right" class="dev">']
    o.append(f'<rect x="8" y="8" width="{W - 16}" height="{H - 16}" rx="22" fill="#1c1d20" stroke="#34363b" stroke-width="2"/>')
    o.append('<rect x="178" y="58" width="364" height="184" rx="8" fill="#0d0e10" stroke="#3a3c41"/>')
    o.append(f'<image x="196" y="76" width="328" height="164" preserveAspectRatio="xMidYMid meet" href="{screens["play"]}"/>')

    def knob(x, y, name, what, g):
        c = G[g]
        return (f'<circle cx="{x}" cy="{y}" r="26" fill="#2b2d31" stroke="{c}" stroke-width="3"/>'
                f'<line x1="{x}" y1="{y}" x2="{x + 13}" y2="{y - 15}" stroke="#e9e9ea" stroke-width="3" stroke-linecap="round"/>'
                + t(x, y + 46, name, 15, c, 700) + t(x, y + 63, what, 12, '#b9bbc0'))

    def key(x, y, name, what, g):
        c = G[g]
        return (f'<circle cx="{x}" cy="{y}" r="15" fill="#2b2d31" stroke="{c}" stroke-width="3"/>'
                + t(x, y + 36, name, 15, c, 700) + t(x, y + 53, what, 12, '#b9bbc0'))

    o.append(key(92, 70, 'K1', 'menu', 'nav'))
    o.append(knob(92, 168, 'E1', 'channel', 'nav'))
    o.append(knob(600, 78, 'E2', 'page', 'nav'))
    o.append(knob(672, 78, 'E3', 'value', 'edit'))
    o.append(key(600, 186, 'K2', '◀ slot', 'edit'))
    o.append(key(672, 186, 'K3', 'slot ▶', 'edit'))
    o.append('</svg>')
    return '\n'.join(o)

def drum_svg():
    # The sixteen pads in Drum mode, bottom row first, with the channel each
    # plays when the drum map's PAD1 is channel 1.
    W, H = 1000, 300
    o = [f'<svg viewBox="0 0 {W} {H}" role="img" aria-label="BeatStep Pro drum pads: the bottom row, pads 1 to 8, play channels 1 to 8; '
         'the top row, pads 9 to 15, play channels 9 to 15; pad 16 plays nothing" class="dev">']
    o.append(f'<rect x="8" y="8" width="{W - 16}" height="{H - 16}" rx="20" fill="#1c1d20" stroke="#34363b" stroke-width="2"/>')
    o.append(t(40, 40, 'Drum mode, PAD1 = CH1', 14, '#b9bbc0', 600, 'start'))
    for r in range(2):
        y = 60 + r * 112
        for i in range(8):
            pad = (1 - r) * 8 + i + 1
            note = 35 + pad
            x = 40 + i * 116
            on = pad <= 15
            g = G['sound'] if on else G['off']
            fill = f'color-mix(in srgb, {G["sound"]} 20%, #1c1d20)' if on else '#232529'
            o.append(f'<rect x="{x}" y="{y}" width="104" height="96" rx="10" style="fill:{fill}" stroke="{g}" stroke-width="2"/>')
            o.append(t(x + 52, y + 26, f'Pad {pad}', 13, '#d4d5d8', 600))
            o.append(t(x + 52, y + 56, f'CH{pad}' if on else '—', 20, '#ffffff' if on else '#6d7077', 700))
            o.append(t(x + 52, y + 80, f'note {note}', 11.5, '#b9bbc0'))
    o.append('</svg>')
    return '\n'.join(o)

def kit_svg():
    # The DEMO kit on one DRUMS channel: what each drum pad plays.
    names = ['808 BD', '808 SD', '808 CH', '808 OH', '808 CP', '808 RS', '808 CB', '808 LT',
             '808 MT', '808 HT', '808 CY', '808 PH', 'EFM BD', 'EFM SD', 'EFM CH', 'EFM CP']
    choke = {3, 4, 12}
    W, H = 1000, 300
    o = [f'<svg viewBox="0 0 {W} {H}" role="img" aria-label="BeatStep Pro drum pads on one DRUMS channel: '
         'bottom row pads 1 to 8 are 808 BD, SD, CH, OH, CP, RS, CB, LT; top row pads 9 to 16 are 808 MT, HT, CY, PH '
         'and EFM BD, SD, CH, CP. The three hats share a choke group." class="dev">']
    o.append(f'<rect x="8" y="8" width="{W - 16}" height="{H - 16}" rx="20" fill="#1c1d20" stroke="#34363b" stroke-width="2"/>')
    o.append(t(40, 40, 'Drum mode, DEMO kit on channel 10', 14, '#b9bbc0', 600, 'start'))
    o.append(t(W - 40, 40, '● choke group 1', 13, G['nav'], 600, 'end'))
    for r in range(2):
        y = 60 + r * 112
        for i in range(8):
            pad = (1 - r) * 8 + i + 1
            x = 40 + i * 116
            fill = f'color-mix(in srgb, {G["sound"]} 20%, #1c1d20)'
            o.append(f'<rect x="{x}" y="{y}" width="104" height="96" rx="10" style="fill:{fill}" stroke="{G["sound"]}" stroke-width="2"/>')
            o.append(t(x + 52, y + 26, f'Pad {pad}', 13, '#d4d5d8', 600))
            o.append(t(x + 52, y + 56, names[pad - 1], 18, '#ffffff', 700))
            o.append(t(x + 52, y + 80, f'note {35 + pad}', 11.5, '#b9bbc0'))
            if pad in choke:
                o.append(f'<circle cx="{x + 90}" cy="{y + 16}" r="6" fill="{G["nav"]}"/>')
    o.append('</svg>')
    return '\n'.join(o)

tpl = open(HERE + '/template.html').read()
tpl = tpl.replace('{{BSP}}', bsp_svg()).replace('{{NORNS}}', norns_svg()).replace('{{DRUMS}}', drum_svg()).replace('{{KIT}}', kit_svg())
for k, v in screens.items():
    tpl = tpl.replace('{{img:' + k + '}}', v)
assert '{{' not in tpl, tpl[tpl.index('{{'):tpl.index('{{') + 40]
open(OUT, 'w').write(tpl)
print(len(tpl) // 1024, 'KB')
