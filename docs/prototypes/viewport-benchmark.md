# Viewport prototype benchmark

| Environment | |
|---|---|
| build | Release |
| cpu | x86_64 |
| cpuCores | 16 |
| dpr | 1 |
| gpus | NVIDIA GeForce RTX 5070 Ti (15995 MB VRAM); AMD Radeon(TM) Graphics (485 MB VRAM) |
| graphicsApi | Direct3D 11 |
| os | Windows 11 Version 26H2 |
| qt | 6.10.3 |
| vsync | off |
| windowSize | 1600x940 |

All times in milliseconds. Orbit = 240 frames rotating the camera. Drag = 120 frames moving a parent object through ProtoSceneModel → SceneBridge.

| Scenario | Objects | Clear prev. (call / frames) | Build | Node creation | First frame | Orbit avg | Orbit p95 | Orbit fps | Render/prep/sync (CPU) | GPU | Draw calls | Pick avg | Pick p95 | Select 100: call / next frame | Drag avg | Drag p95 | Write/frame | Working set MB |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Demo scene | 10 | 0.3 / 122.7 | 1.1 | 0.4 | 4.8 | 5.62 | 6.16 | 178 | 2.21 / 1.25 / 0.24 | 0.05 | 18 | 0.003 | 0.003 | 0.54 / 4.2 | 5.57 | 6.01 | 0.161 | 121 |
| 100 objects | 100 | 0.2 / 9.2 | 7.3 | 2.1 | 9.7 | 5.59 | 6.01 | 179 | 2.43 / 1.37 / 0.24 | 0.07 | 115 | 0.019 | 0.034 | 1.47 / 10.0 | 5.55 | 6.19 | 0.163 | 142 |
| 1,000 objects | 1000 | 1.0 / 7.8 | 65.0 | 20.5 | 62.2 | 5.90 | 6.44 | 170 | 4.67 / 3.15 / 0.23 | 0.23 | 1105 | 0.165 | 0.171 | 1.74 / 10.7 | 5.71 | 6.60 | 0.166 | 302 |
| 2,500 objects | 2500 | 9.3 / 71.4 | 164.6 | 51.9 | 150.6 | 11.85 | 12.15 | 84 | 10.76 / 7.14 / 0.26 | 1.14 | 2755 | 0.415 | 0.427 | 1.83 / 11.4 | 11.99 | 13.63 | 0.181 | 560 |
| 5,000 objects | 5000 | 25.2 / 908.2 | 362.5 | 113.3 | 346.8 | 24.75 | 25.04 | 40 | 23.35 / 15.82 / 0.27 | 3.36 | 5505 | 0.857 | 0.936 | 1.81 / 38.9 | 24.26 | 25.68 | 0.202 | 989 |
| 10,000 instances | 10000 inst. | 54.0 / 11.4 | 0.1 | – | 7092.0 | 5.62 | 6.20 | 178 | 2.18 / 1.20 / 0.22 | 0.50 | 5 | 1.310 | 1.356 | – | – | – | – | 716 |
| 50,000 instances | 50000 inst. | 0.2 / 6.1 | 0.1 | – | 5.6 | 5.62 | 6.00 | 178 | 2.16 / 1.22 / 0.23 | 0.47 | 5 | 6.531 | 6.605 | – | – | – | – | 726 |
