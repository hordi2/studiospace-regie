# StudioSpace · Régie

Logiciel de régie live et podcast de StudioSpace (Kinshasa), pour Mac et Windows.
Il sert aux podcasts, aux lives multi-plateformes et aux cultes en direct.

Le dépôt est privé et réservé à l'équipe StudioSpace. Le moteur vidéo est
[libobs](https://github.com/obsproject/obs-studio) (licence GPL v2+) ; l'usage
interne est compatible avec cette licence.

## Où on en est

Phase 2 : prototypes techniques. Le détail est dans [docs/PROTOTYPES.md](docs/PROTOTYPES.md).

| Prototype | Sujet | État |
|---|---|---|
| P1 | Moteur libobs Mac + Windows | en cours |
| P2 | 10 à 20 caméras NDI | à faire |
| P3 | Invités à distance (SRT) | à faire |
| P4 | 20 pistes audio USB | à faire |
| P5 | Enregistrement ISO 8×4K | à faire |
| P6 | Direct 4 plateformes, avec et sans relais | à faire |
| P7 | Caméra téléphone | à faire |
| P8 | Sous-titres et switch par la voix | à faire |

## Lancer le prototype 1

```
studiospace                         # fenêtre de régie
studiospace --sources 16            # 16 caméras simulées
studiospace --resolution 3840x2160 --fps 30 --sources 8
studiospace --media clip4k.mp4 --sources 8 --bench 120   # mesure 2 min, sans fenêtre
studiospace --snapshot programme.png                       # image du programme
```

`--bench` écrit un rapport JSON (`rapport_p1.json` par défaut) et sort avec le
code 0 si moins de 0,1 % des images sont en retard.

Sur Mac, `STUDIOSPACE_GRAPHICS=libobs-metal` essaie le moteur Metal au lieu d'OpenGL.

## Compiler

La compilation Mac et Windows tourne sur GitHub à chaque envoi
(`.github/workflows/build.yml`) : libobs 33 est compilé une fois puis gardé en cache.

En local, il faut libobs (installé ou compilé) et Qt 6 :

```
cmake -S . -B build -DCMAKE_PREFIX_PATH="<libobs>;<Qt>"
cmake --build build --config Release
```

Sous Linux (machine de développement seulement) : `apt install libobs-dev obs-studio qt6-base-dev`.

## Organisation du code

- `src/engine.*` : démarrage de libobs, réglages vidéo et audio, scène de test.
- `src/previewwidget.*` : l'aperçu du programme dans la fenêtre.
- `src/mainwindow.*` : la fenêtre de régie (couleurs de la charte).
- `src/bench.*` : la mesure sans fenêtre et son rapport.
- `src/platform_*` : ce qui change entre macOS, Windows et Linux.
