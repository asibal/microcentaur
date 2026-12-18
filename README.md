# Micro Centaur

Port of the [Chow Centaur/Klon Centaur (Jatin Chowdhury/ChowDSP)](https://github.com/jatinchowdhury18/KlonCentaur) as an effect for the Livtra Resona Box.

This is meant to be used inside the RBOX95 App on Livtra Resona Box.

Ported using Deepseek V4.1 Flash.

## Controls

| Control | What it does |
| --- | --- |
| GAIN | Input drive and overdrive amount, 0 to 100% |
| TREBLE | High-frequency tone control, 0 to 100% (warmer to brighter) |
| LEVEL | Output volume, 0 to 100% (0% is near silent) |

Only the Traditional and Mono modes are implemented.

## Changes

- 1.0.0: First version, a mono port of the ChowCentaur traditional circuit model with Gain, Treble, and Level controls.

## License

This project is distributed under the GNU General Public License v3.0 (GPL-3.0) because it is built with the Resona SDK. It includes a port of ChowCentaur (Copyright (c) 2020, jatinchowdhury18), used under the BSD 3-Clause License. See [LICENSE](LICENSE), [LICENSE-ChowCentaur](LICENSE-ChowCentaur), and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
