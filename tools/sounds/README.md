# tools/sounds

Generator for the built-in default sounds in `source/apps/server/defaultAssets/audio/`, which the Coin Rush sample
and the Welcome scene use. Python 3 with NumPy.

```
python tools/sounds/generate.py                 # everything, about a minute
python tools/sounds/generate.py planet_hum      # only the sounds named
```

The output is committed, so building the engine never needs Python. Output is deterministic with the same Python,
NumPy and math library; floating-point differences across platforms may change a sample by one step. Re-run it and
commit the result whenever a sound changes.

Everything is synthesized, so no recorded material is used. The Coin Rush sounds are mono 16-bit PCM WAV at
22,050 Hz. The Welcome sounds are 16-bit FLAC at 32,000 Hz, mono except for the music, to keep the repository small.

| File | Length | Sound |
| --- | --- | --- |
| `coin_pickup.wav` | 0.35 s | two rising notes, played where a coin is collected |
| `arena_loop.wav` | 8 s | a soft pad that loops without a seam: every tone and swell completes whole cycles |
| `welcome_theme.flac` | 96 s | the Welcome music: fingerpicked guitar, piano, ukulele, bass, cajon, glockenspiel and strings |
| `planet_hum.flac` | 16 s | a slowly breathing choir of low tones, for the Earth |
| `moon_chimes.flac` | 20 s | sparse glass bells, one orbit of the Moon long |
| `ring_hum.flac` | 6 s | a singing hoop that swells as it turns, one turn of the middle spinner ring long |
| `portal_swirl.flac` | 6 s | a softly pulsing chord under rising glass arpeggios, for the portal |
| `watcher_scan.flac` | 4 s | a small motor and a soft two-note scan, for the Watcher |
| `cart_roll.flac` | 4 s | wooden wheels rumbling, with worn spots and a rattling load, for the cart |
| `ball_roll.flac` | 4 s | a ball rolling over a hard floor, for Buddy |
| `lift_motor.flac` | 4 s | a smooth electric motor, for the Lift and the Ferry |
| `pad_bounce.flac` | 0.9 s | something landing on a taut skin over a tuned bar, on D5, for the Bounce Pad |
| `block_knock.flac` | 0.35 s | toy blocks knocking together, for the tower |
| `birdsong.flac` | 24 s | a robin, a tit and a far-off dove, for the day |
| `night_crickets.flac` | 12 s | field crickets near and far, for the night |

## Layout

- `generate.py` writes every file, and holds the Coin Rush sounds.
- `welcome_theme.py` is the score: chords, melody, and how loud each part is in each bar.
- `welcome_effects.py` holds the landmark sounds, and `welcome_reactions.py` those of what moves, gets hit or follows
  the sun.
- `synth.py` holds the instruments, noise and room, and `flac.py` the encoder.

The Welcome loops have no seam because everything wraps around: a note or reverb tail that runs past the end carries
on at the start. The music is in D major and the pitched landmark sounds stay close to D and A, so they fit together
wherever the player stands. A new sound in the scene should do the same.

Model the event, not the waveform. Steady filtered noise reads as static, and evenly spaced clean tones read as an
8-bit game. Real sounds are uneven: a rolling ball is a dense stream of unequal bumps ringing its body, and no two
plucks of a string start alike. Machines are the exception: a motor that flutters sounds broken, so keep
it steady.
