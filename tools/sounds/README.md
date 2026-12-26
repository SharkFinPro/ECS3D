# tools/sounds

Generator for the built-in default sounds in `source/apps/server/defaultAssets/audio/`, which the Coin Rush sample
uses. Python 3, standard library only.

```
python tools/sounds/generate.py
```

The output is committed, so building the engine never needs Python. Output is deterministic with the same Python
and math library; floating-point differences across platforms may change a sample by one step. Re-run it and commit
the result whenever a sound changes.

Both files are mono 16-bit PCM WAV at 22,050 Hz, synthesized from sine tones, so no recorded material is used.

| File | Length | Sound |
| --- | --- | --- |
| `coin_pickup.wav` | 0.35 s | two rising notes, played where a coin is collected |
| `arena_loop.wav` | 8 s | a soft pad that loops without a seam: every tone and swell completes whole cycles |
