# Phase 2 · Prototypes techniques

Plan validé par Hordi le 5 décembre 2026. Chaque prototype a un critère de
réussite chiffré, mesuré sur la machine du studio.

## P1 · Moteur libobs Mac + Windows

But : prouver que libobs démarre dans notre propre application, compose une
scène de 10 à 20 sources et tient le rythme, sur Mac et sur Windows.

Critère de réussite : moins de 0,1 % d'images en retard pendant 2 heures, à
1080p60 avec 16 sources, puis à 4K30 avec 8 sources.

Fait :
- application Qt 6 + libobs qui démarre, charge les modules et compose une
  grille de caméras simulées (jusqu'à 32) ;
- fenêtre de régie aux couleurs de la charte avec les mesures en direct ;
- mode `--bench` qui mesure sans fenêtre et écrit un rapport JSON ;
- mode `--snapshot` qui enregistre une image du programme ;
- compilation automatique Mac et Windows sur GitHub.

Premières mesures (5 décembre 2026, serveur de développement Linux, rendu
logiciel sans carte graphique, couleurs unies) : 16 et 32 sources à 1080p60,
0 image en retard sur 6 s. Ce n'est pas la mesure de référence : elle se fera
sur la machine du studio, avec des vidéos réelles (`--media`).

Reste à faire :
- mesurer sur le Mac Studio et le PC RTX, 2 heures, avec des fichiers 4K ;
- comparer OpenGL et Metal sur Mac ;
- empaqueter l'application (libobs, modules et données à côté de l'exécutable) ;
- vérifier l'aperçu dans la fenêtre sur Mac et Windows (sous Linux en écran
  virtuel, l'aperçu ne prend pas la bonne taille ; le rendu du programme, lui,
  est correct d'après `--snapshot`).

## P2 à P8

Voir le plan de la phase 2 (StudioSpace_Phase2_Prototypes_techniques.pdf).
