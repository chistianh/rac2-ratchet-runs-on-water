# Run on Mud & Water

A native mod for [OpenRAC](https://openrac.dev)'s port of **Ratchet & Clank 2 / Going Commando
(PAL)**. Ratchet runs like a ninja: when he sinks in the mud or swims, mash **X** and he sprints
across the surface, arms out, with a stride of his own.

*(Español más abajo.)*

## Install

In the OpenRAC launcher, **Mods → Add from a link**, and paste this repository's address. The
launcher downloads the right build for your computer and offers updates.

## How to play

**Mud (Oozla)**

- When Ratchet starts sinking, mash **X**: two quick presses and he runs on the mud.
- Keep mashing to keep running. The left stick steers (relative to the camera); with no stick he
  runs straight ahead.
- **X + Square** while running: his double jump, forward, to climb out onto a ledge or a curb.
- Reach solid ground and the game takes over again. Stop mashing and he drops back into the mud:
  the game's own rule still holds, the third time in he sinks for good.

**Water (Tabora, Notak, Dobbo...)**

- While swimming or floating, mash **X** and he runs on the water.
- **X + Square** while in the water: the game's normal water jump.
- While he runs, the shark doesn't get him. Stop and swim, and it comes back.

The pause menu works as usual: the mod leaves X alone there.

## Footstep sounds (optional)

The mod ships **no sounds**. To hear footsteps, put your own sound files in the mod's folder (the
one with `openrac-mod.json`):

- mud: `pisada1.wav`, `pisada2.wav`... up to `pisada4` (or one `pisada.wav`)
- water: `agua1.wav`... up to `agua4` (or one `agua.wav`)

`.ogg` works too. Each step plays one of them at a slightly different pitch. Without them, the mod
is silent.

## What it needs

- OpenRAC with the mod interface 1.35 or later, Ratchet & Clank 2 **PAL** (other regions are not
  supported yet).
- A few late levels have no water running yet: there X is the game's normal swim.

## Build

```sh
python3 tools/fetch_sdk.py
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Pushing a tag `v<version>` builds it on every platform and publishes the release
(`.github/workflows/build.yml`).

Made with the help of Claude (an AI assistant). Licence: GPL-3.0-or-later.

---

# Correr sobre el lodo y el agua

Mod nativo para el port de **Ratchet & Clank 2 (PAL)** de OpenRAC. Cuando Ratchet se hunde en el
lodo o nada, machaca **X** y corre sobre la superficie, como un ninja.

- **Lodo (Oozla):** al hundirse, machaca X para correr; sigue machacando para no caer. El stick
  izquierdo lo dirige. **X + Cuadrado** corriendo: doble salto hacia delante, para subir a un
  bordillo. Al pisar suelo firme vuelve el control normal. Si dejas de machacar cae al lodo, y a la
  tercera se hunde, como en el juego.
- **Agua (Tabora, Notak, Dobbo...):** nadando, machaca X para correr sobre el agua; **X + Cuadrado**
  es el salto normal del agua. Corriendo, el tiburón no te pilla.
- **Sonidos (opcional):** el mod no trae ninguno. Pon tus propios `pisada1.wav`... y `agua1.wav`...
  (o `.ogg`) en la carpeta del mod.
- Solo PAL. Hecho con ayuda de Claude (una IA). Licencia GPL-3.0-or-later.
