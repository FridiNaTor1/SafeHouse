# Quay at dusk · Kade in de schemering

## English

Both editors load the same original synthetic 1152 × 648 RGB8 SDR frame. Use the bright lanterns on either side for bloom, the mortar and ironwork for sharpening, and the moonlit sky and dark hull for colour. The geometry, shading and water are generated in `quay.py` without any input assets. This image supplies colour only. It has no game camera, lamp records, depth or material buffers.

From the source repository root, check the native copy with the command below. Add the path to `slyforge/lab/quay.png` in a Pages checkout as a second argument to verify both. Omit `--check` to regenerate the specified PNG files. Rendering requires Python, NumPy and Pillow only for development. Both previews read the supplied PNG directly.

## Nederlands

Beide editors laden hetzelfde zelfgemaakte synthetische SDR-beeld van 1152 × 648 pixels in RGB8. Vergelijk de gloed rond beide lantaarns, de scherpte van voegen en smeedwerk en de kleuren van de maanlucht en de donkere boot. `quay.py` berekent alle vormen, belichting en water zonder externe beelden. Het voorbeeld bevat alleen kleur. Er zijn geen spelcamera, lampgegevens, diepte- of materiaalbuffers.

Controleer de desktopversie met onderstaande opdracht vanuit de hoofdmap van de broncode. Voeg het pad naar `slyforge/lab/quay.png` in een Pages-werkmap toe als tweede bestand om beide kopieën te controleren. Laat `--check` weg om de opgegeven PNG-bestanden opnieuw te genereren. Python, NumPy en Pillow zijn alleen nodig voor de ontwikkeling. Beide editors lezen rechtstreeks de meegeleverde PNG.

## Python 3.12.1 · NumPy 2.2.6 · Pillow 11.3.0

```powershell
python -B tools/SlyForgeSDK/shaders/fixture/quay.py --check tools/SlyForgeSDK/native/SlySdk.Native/Assets/Studio/quay.png
```

SHA-256 `52d22879080a65015aec05362a2cd7d446c5e9022fcbec29f959a3dcb5a005a1`

| Pixel (x, y) · top left / linksboven | R | G | B |
| --- | ---: | ---: | ---: |
| 222, 283 | 255 | 255 | 255 |
| 696, 112 | 254 | 250 | 227 |
| 858, 527 | 10 | 18 | 35 |
| 837, 517 | 139 | 94 | 70 |
