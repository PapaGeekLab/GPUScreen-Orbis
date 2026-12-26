# GPUScreen-Orbis · PS4 GPU Screen (SNES)

*Un projet [PapaGeekLab](https://papageeklab.com) · A PapaGeekLab project.* Sur la console, l'appli s'appelle **GPU Screen SNES** · On the console, the app is called **GPU Screen SNES**.

📦 [Releases](https://github.com/PapaGeekLab/GPUScreen-Orbis/releases) · Paquet gratuit, non commercial · Free, non-commercial package.

**Français** · [English](#english)

## Français

**PS4 GPU Screen** est un émulateur **Super Nintendo** pour **PS4 jailbreakée** dont l'image est agrandie et filtrée par la **puce graphique** de la console (Vulkan), et non par le processeur.

L'émulation est faite par **Snes9x**. Chaque image du jeu est envoyée à la puce, qui la remet en plein écran (1920×1080) avec l'un des quatre filtres :

| Filtre | Rendu |
|---|---|
| **Pixels nets** | des carrés parfaitement nets |
| **Net + lissé** | net, sans « vagues » entre les pixels (sharp bilinear) |
| **Lignes de télé** | lignes sombres entre les lignes de l'image |
| **CRT** (par défaut) | vieille télé : écran bombé, coins arrondis, lignes, masque de couleurs |

À notre connaissance, c'est la première fois qu'un émulateur homebrew PS4 fait faire ses filtres à la puce graphique : la puce s'occupe de l'image, le processeur garde tout son temps pour le jeu (60 images/s constantes, environ 4 ms de calcul par image pour Snes9x sur PS4 « Fat »).

- Pilote Vulkan : **Mesa RADV** avec la couche GNM de la boîte à outils [Crema](https://github.com/iHaiDeeZ/Crema).
- Affichage : notre propre petite couche (`ecran_ps4.cpp`) qui donne trois images à VideoOut et met le changement d'image dans la file de la puce.
- **Jailbreak obligatoire** (paquet homebrew). Testé sur PS4 « Fat », firmware 11.00, GoldHEN.

### Utilisation

1. Installer `GPUScreen-SNES-v1.0.pkg` avec l'installateur de paquets de la PS4 jailbreakée.
2. Copier **tes propres** jeux Super Nintendo (`.sfc`, `.smc`, `.zip`…) dans `/data/gpuscreen/roms/snes/` (par FTP).
3. Pour choisir le jeu, écrire son nom de fichier dans `/data/gpuscreen/jeu.txt` (sinon le premier jeu du dossier, par ordre alphabétique, est lancé).
4. Lancer **GPU Screen SNES**.

| Touche | Action |
|---|---|
| Croix, Rond, Carré, Triangle | B, A, Y, X |
| L1 / R1 | L / R |
| OPTIONS | Start |
| L2 ou R2 | Select |
| croix directionnelle ou stick gauche | croix |
| **R3** | filtre suivant (gardé pour la fois suivante) |
| bouton **PS** | quitter |

- Sauvegardes de la cartouche (pile) : `/data/gpuscreen/snes/sram/<jeu>.srm`, écrites toutes les 10 secondes si elles changent.
- Journal (mesures, erreurs) : `/data/gpuscreen/log.txt`.
- Un autre lanceur peut donner le jeu avec l'argument `rom=<chemin complet>`.

Aucun jeu n'est fourni : utilise uniquement des copies de jeux que tu possèdes.

### Compiler

Voir [build.sh](build.sh) (WSL Ubuntu 24.04, boîte à outils Crema) puis [package.ps1](package.ps1) (Windows, OpenOrbis PkgTool).

### Licence

Notre code est sous licence **MIT**. Le paquet contient **Snes9x**, qui n'autorise que l'usage **non commercial** : le paquet est gratuit et ne doit pas être vendu. Voir [NOTICE.md](NOTICE.md).

---

## English

**PS4 GPU Screen** is a **Super Nintendo** emulator for **jailbroken PS4** whose picture is scaled and filtered by the console's **GPU** (Vulkan), not by the CPU.

Emulation is done by **Snes9x**. Every frame is sent to the GPU, which draws it full screen (1920×1080) with one of four filters:

| Filter | Look |
|---|---|
| **Sharp pixels** | perfectly sharp squares |
| **Sharp + smooth** | sharp, without uneven pixels (sharp bilinear) |
| **TV lines** | dark lines between the picture's lines |
| **CRT** (default) | old TV: curved screen, rounded corners, scanlines, colour mask |

As far as we know, this is the first PS4 homebrew emulator that hands its filters to the GPU: the GPU takes care of the picture and the CPU keeps all its time for the game (a steady 60 fps, about 4 ms of work per frame for Snes9x on a PS4 "Fat").

- Vulkan driver: **Mesa RADV** with the GNM back end of the [Crema](https://github.com/iHaiDeeZ/Crema) toolchain.
- Display: our own small layer (`ecran_ps4.cpp`) that registers three images with VideoOut and queues each flip on the GPU.
- **Jailbreak required** (homebrew package). Tested on PS4 "Fat", firmware 11.00, GoldHEN.

### Usage

1. Install `GPUScreen-SNES-v1.0.pkg` with the jailbroken PS4's package installer.
2. Copy **your own** Super Nintendo games (`.sfc`, `.smc`, `.zip`…) to `/data/gpuscreen/roms/snes/` (over FTP).
3. To pick the game, write its file name in `/data/gpuscreen/jeu.txt` (otherwise the first game of the folder, in alphabetical order, starts).
4. Start **GPU Screen SNES**.

| Button | Action |
|---|---|
| Cross, Circle, Square, Triangle | B, A, Y, X |
| L1 / R1 | L / R |
| OPTIONS | Start |
| L2 or R2 | Select |
| D-pad or left stick | D-pad |
| **R3** | next filter (remembered) |
| **PS** button | quit |

- Cartridge saves (battery): `/data/gpuscreen/snes/sram/<game>.srm`, written every 10 seconds when they change.
- Log (timings, errors): `/data/gpuscreen/log.txt`.
- Another launcher can pass the game with the argument `rom=<full path>`.

No game is included: use only copies of games you own.

### Building

See [build.sh](build.sh) (WSL Ubuntu 24.04, Crema toolchain), then [package.ps1](package.ps1) (Windows, OpenOrbis PkgTool).

### License

Our code is under the **MIT** license. The package contains **Snes9x**, which allows **non-commercial** use only: the package is free and must not be sold. See [NOTICE.md](NOTICE.md).

---

## Signaler un problème · Report a problem

Ouvre une [issue](https://github.com/PapaGeekLab/GPUScreen-Orbis/issues) avec le modèle de la console, la version de GoldHEN, le filtre utilisé et le contenu de `/data/gpuscreen/log.txt` (jamais de jeu ni de lien vers un jeu).

Open an [issue](https://github.com/PapaGeekLab/GPUScreen-Orbis/issues) with your console model, GoldHEN version, the filter used and the content of `/data/gpuscreen/log.txt` (never a game or a link to one).
