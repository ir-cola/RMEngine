# 立体音響 (HRTF) の測定データを、エンジンに入れる形 (C++ の表) に変える (docs/AUDIO_MIXER.md 9 章)。
#
#   元   MIT Media Lab の KEMAR (頭の模型) の HRTF。Bill Gardner と Keith Martin、1994。diffuse.zip (拡散音場で整えた物。
#        ヘッドホン向け。44.1 kHz・128 サンプル・左右の対。方位 0..180 度だけ: 左右は同じ形の頭として裏返して使う)
#        https://sound.media.mit.edu/resources/KEMAR.html (名前を書けば、使い方の制限は無い: licenses/mit_kemar.txt)
#   先   plugins/rm_engine/audio/runtime/third_party/KemarHrtf.inc (Hrtf.cpp が読む。手で直さない)
#
# 使い方: python -I tools/make_hrtf_kemar.py <diffuse.zip のパス>
#   (zip はリポジトリに入れない。sound.media.mit.edu から落とす。約 0.2 MB)
import io
import os
import struct
import sys
import wave
import zipfile


def main():
    if len(sys.argv) != 2:
        print("使い方: python -I tools/make_hrtf_kemar.py <diffuse.zip>")
        return 1
    z = zipfile.ZipFile(sys.argv[1])
    points = []
    for name in sorted(z.namelist()):
        if not name.endswith('.wav'):
            continue
        base = os.path.basename(name)  # H-10e025a.wav
        if not base.startswith('H') or 'e' not in base:
            continue
        elev_s, rest = base[1:].split('e', 1)
        elevation = int(elev_s)
        azimuth = int(rest[:3])
        w = wave.open(io.BytesIO(z.read(name)))
        if w.getnchannels() != 2 or w.getsampwidth() != 2 or w.getframerate() != 44100 or w.getnframes() != 128:
            print('形が違う:', name)
            return 1
        data = w.readframes(128)
        s = struct.unpack('<256h', data)
        left, right = list(s[0::2]), list(s[1::2])  # (0 番 = 左耳、1 番 = 右耳)
        points.append((elevation, azimuth, left, right))
    points.sort(key=lambda p: (p[0], p[1]))
    # 右 (90 度) の音は右耳が大きい: 左右の取り違えの確かめ
    for e, a, l, r in points:
        if e == 0 and a == 90:
            assert sum(x * x for x in r) > 4 * sum(x * x for x in l), '左右が逆'
    here = os.path.dirname(os.path.abspath(__file__))
    out = os.path.join(here, '..', 'plugins', 'rm_engine', 'audio', 'runtime', 'third_party', 'KemarHrtf.inc')
    lines = [
        '// 生成: tools/make_hrtf_kemar.py (手で直さない)。',
        '// MIT Media Lab の KEMAR の HRTF (Bill Gardner・Keith Martin、1994。diffuse.zip: 拡散音場で整えた物)。',
        '// https://sound.media.mit.edu/resources/KEMAR.html  使い方の制限なし。名前を書く (licenses/mit_kemar.txt)。',
        '// 1 行 = 1 方向: 仰角 (度)・方位 (度。0 = 前、90 = 右。0..180 だけ)・左耳 128・右耳 128 (16 ビット、44.1 kHz)。',
        '#pragma once',
        '',
        'inline constexpr int kKemarRate = 44100;',
        'inline constexpr int kKemarLength = 128;',
        'inline constexpr int kKemarCount = %d;' % len(points),
        'inline constexpr short kKemar[kKemarCount][2 + 2 * kKemarLength] = {',
    ]
    for e, a, l, r in points:
        lines.append('    {%d, %d, %s},' % (e, a, ', '.join(str(x) for x in l + r)))
    lines.append('};')
    with open(out, 'w', encoding='utf-8', newline='\r\n') as f:
        f.write('\n'.join(lines) + '\n')
    print('書いた:', os.path.normpath(out), len(points), '方向')
    return 0


if __name__ == '__main__':
    sys.exit(main())
