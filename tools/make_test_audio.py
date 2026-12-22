import math
import os
import struct
import sys
import wave

OUT = sys.argv[1] if len(sys.argv) > 1 else r"D:\r1fw\work\shelf_card\music"
os.makedirs(OUT, exist_ok=True)


def synth(path, rate, channels, notes, seconds_per_note, amp=0.55):
    frames = []
    for freq, dur in notes:
        n = int(dur * rate)
        for i in range(n):
            t = i / rate
            env = 0.0
            attack = 0.02
            release = 0.12
            if t < attack:
                env = t / attack
            elif t > dur - release:
                env = max(0.0, (dur - t) / release)
            else:
                env = 1.0
            # a soft bell-like tone: fundamental + a quiet octave and fifth
            s = (math.sin(2 * math.pi * freq * t) * 0.75
                 + math.sin(2 * math.pi * freq * 2 * t) * 0.15
                 + math.sin(2 * math.pi * freq * 1.5 * t) * 0.10)
            value = int(max(-1.0, min(1.0, s * env * amp)) * 32767)
            if channels == 1:
                frames.append(struct.pack("<h", value))
            else:
                frames.append(struct.pack("<hh", value, int(value * 0.9)))
    with wave.open(path, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(b"".join(frames))


C4, D4, E4, F4, G4, A4, B4 = 261.63, 293.66, 329.63, 349.23, 392.00, 440.00, 493.88
C5, D5, E5, G5 = 523.25, 587.33, 659.25, 783.99

# 8 seconds, 44.1 kHz stereo
synth(os.path.join(OUT, "demo-01-morning.wav"), 44100, 2,
      [(C4, 0.5), (E4, 0.5), (G4, 0.5), (C5, 1.0),
       (G4, 0.5), (E4, 0.5), (C4, 1.0),
       (C4, 0.5), (E4, 0.5), (G4, 0.5), (C5, 1.0),
       (E5, 0.5), (D5, 0.5), (C5, 0.5)][:16], 0.5)

# 6 seconds, 48 kHz stereo
synth(os.path.join(OUT, "demo-02-sunset.wav"), 48000, 2,
      [(A4, 0.5), (C5, 0.5), (E5, 0.5), (D5, 0.5),
       (C5, 0.5), (A4, 0.5), (G4, 0.5), (A4, 0.5),
       (E5, 0.5), (D5, 0.5), (C5, 0.5), (A4, 0.5)], 0.5)

# 6 seconds, 44.1 kHz mono (checks mono-to-stereo conversion)
synth(os.path.join(OUT, "demo-03-night.wav"), 44100, 1,
      [(G4, 0.5), (B4, 0.5), (D5, 0.5), (G5, 0.5),
       (D5, 0.5), (B4, 0.5), (G4, 0.5), (D4, 0.5),
       (B4, 0.5), (G4, 0.5), (D4, 0.5), (G4, 0.5)], 0.5)

for name in sorted(os.listdir(OUT)):
    if name.endswith(".wav"):
        p = os.path.join(OUT, name)
        with wave.open(p, "rb") as w:
            print(name, w.getnchannels(), "ch", w.getframerate(), "Hz",
                  round(w.getnframes() / w.getframerate(), 2), "s")
