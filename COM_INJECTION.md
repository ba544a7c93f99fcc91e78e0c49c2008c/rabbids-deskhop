# Injection clavier/souris via le port COM

Permet de piloter **l'autre PC** en envoyant des séquences clavier/souris
prédéfinies sur un **port COM (série/CDC)** exposé par la carte contrôleur. Le
vocabulaire des *steps* est aligné sur le projet `remote-hid`, pour un même
modèle mental d'un projet à l'autre.

```
  PC A ──USB── Carte A (DH_INJECT)            Carte B (build normal)  ──USB── PC B
   │           expose un port COM                HID uniquement                │
   └─ tu envoies des commandes ──► parse ──► UART ──► handlers HID ──► injecté ┘
```

- **Une seule image** `DH_INJECT` pour les deux cartes. Le port COM n'existe que sur
  la **carte A** (contrôleur) : c'est décidé au démarrage, **avant** l'énumération
  USB (`cdc_enabled`, `initial_setup()`), à partir du câblage de la carte :
  l'isolateur pilote `GP13` (RX de A) **et** `GP17` (RX de B) est flottant. Toute
  autre lecture, y compris une lecture incohérente, donne HID seulement. Le choix
  ne change plus jusqu'au redémarrage.
- La **carte B** (cible) n'expose donc **jamais** de port COM, même avec cette image,
  même au premier démarrage, même en mode config : elle ne peut servir que les
  descripteurs HID (`desc_configuration_hid` / `_config_hid`). Ses handlers
  `handle_keyboard_uart_msg` / `handle_mouse_abs_uart_msg` injectent tout rapport
  reçu par UART, indépendamment de la sortie active. Elle doit tourner **ce
  firmware** : un DeskHop d'origine copierait les déplacements relatifs injectés
  dans sa position de curseur, et n'envoie pas la présence (PC, clavier, souris)
  du heartbeat.
- La recopie automatique entre cartes est donc sans danger : B peut recevoir
  l'image `DH_INJECT` de A, il reste HID seulement.

> ⚠️ **Sécurité.** Injecter des frappes arbitraires dans un PC depuis l'autre
> carte est une capacité puissante (c'est la surface durcie par le commit
> « harden UART protocol against remote firmware triggers »). Elle est donc
> **opt-in à la compilation** (`DH_INJECT`), jamais activée par défaut : une
> carte buildée normalement n'expose aucun port COM et ne parse aucune commande.

---

> Voir aussi [KEY_ROUTING.md](KEY_ROUTING.md) : le pavé numérique et Ctrl droit peuvent
> rester réservés au PC A même quand la sortie active est B, pour piloter
> l'injection pendant qu'on travaille sur B.

## 1. Build

```bash
# Image des deux cartes (COM sur A seulement)
cmake -S . -B build-ctrl -DDH_INJECT=ON && cmake --build build-ctrl

# Image sans aucun COM (DeskHop « classique »)
cmake -S . -B build && cmake --build build
```

CI (`.github/workflows/build.yml`, runner Proxmox `docker-rabbids-deskhop`) : artefact
`deskhop-<sha>` avec `deskhop-inject.uf2` et `SHA256SUMS`. L'image sans COM n'est
pas publiée : sur la même échelle de version, elle se propagerait par recopie et
supprimerait le port COM de A, donc le flash à distance.

### Version et recopie A → B

Une carte recopie l'image de l'autre quand l'autre tourne une version **plus
haute** (heartbeat). La version (uint16 de la metadata) vaut par défaut le nombre
d'**heures depuis 2026-01-01 UTC au build** (calculée par `misc/crc32.py` à chaque édition
de liens, même en build incrémental ; `DH_FW_VERSION=<n>` pour forcer).
Elle croît donc à chaque build : flasher A suffit, B suit tout seul (LED de B qui
clignote pendant la copie, ~1-2 min). Deux builds dans la même heure ont la même
version : B ne recopie pas le second (`-DDH_FW_VERSION=` pour forcer). Une
image **plus ancienne** que celle de B, flashée sur A, serait aussitôt écrasée par
celle de B.

### Flasher sans intervention (`/bootsel`)

Sur A, `/bootsel` répond `bootsel confirm <code>` (code aléatoire, 10 s, un seul
essai). `/bootsel <code>` relâche tout sur les deux PC (comme `/abort`), répond
`ok`, puis redémarre A dans le bootloader ROM (lecteur `RPI-RP2` sur le PC A), où
l'on copie le `.uf2`. Entre `ok` et le redémarrage, toute ligne est refusée
(`err bootsel pending`) et le redémarrage attend que les relâchements soient partis
vers les deux PC (1,5 s au plus). Le code à confirmer protège contre un envoi par erreur : ce
n'est pas une authentification. Quiconque ouvre le port COM sur le PC A peut
reflasher A, puis B par recopie. Garde-fous : compilé seulement avec `DH_INJECT`,
port COM sur A seulement, `DISABLE_FW_UPGRADE=1` le coupe (`err bootsel: disabled`),
refusé pendant une recopie dans les deux sens : A reçoit (`err bootsel: firmware copy …`)
ou B lit l'image de A depuis moins de 3 s (`err bootsel: the other board is copying …`).
C'est aussi refusé quand B est joignable mais encore sur une version plus ancienne
(`peer_ver<ver`), car sa copie va démarrer ; `/bootsel <code> force` passe outre, par
exemple pour un B qui ne recopie jamais. Côté B, une copie sans réponse depuis 3 s est
abandonnée puis reprise depuis zéro au heartbeat suivant (le CRC final protège). Côté kiosk, l'agent et
le trigger refusent toute ligne `/…` venue du réseau.

Outil : `rabbids-deskhop-flash` (dépôt `rabbids-kiosk`, `hid/`). Il contrôle la
version, envoie `/bootsel`, copie l'image, vérifie `ver=`, puis attend `peer_ver=`.
Le raccourci **Shift G + Shift D + A** et le bouton **BOOTSEL** restent la voie
manuelle, et le seul repli si A ne répond plus.

## 2. Utilisation

Ouvre le port COM du contrôleur (p. ex. `/dev/ttyACM0`, `COM3`) et envoie **une
commande par ligne**. Une séquence = plusieurs lignes exécutées dans l'ordre.
Chaque ligne reçoit `ok` ou `err`.

```bash
stty -F /dev/ttyACM0 raw -echo   # indispensable sous Linux, voir ci-dessous
printf 'target remote\n type hello\n key enter\n' > /dev/ttyACM0
```

> Sous Linux, un `ttyACM` s'ouvre en mode « cooked » avec **écho** : les réponses
> `ok`/`err` de la carte seraient renvoyées à la carte comme des commandes. Passer
> le port en `raw -echo` avant le premier envoi.

## 3. Vocabulaire des commandes (steps)

Le vocabulaire et les **options combinables** sont calqués sur les outils de
`remote-hid` (`keyboard_key`, `keyboard_shortcut`, `mouse_click`, `mouse_drag`,
`mouse_down`/`mouse_up`…), adaptés à une syntaxe en ligne.

| Commande | remote-hid | Effet |
|---|---|---|
| `type <texte>` | `keyboard_type` | Tape le texte littéral (ASCII, layout US) |
| `key <chord>` | `keyboard_key` | Tape **un** accord : presse puis relâche. Ex. `key enter`, `key ctrl+alt+del` |
| `shortcut <chord> [chord…]` | `keyboard_shortcut` | Tape **une suite** d'accords dans l'ordre. Ex. `shortcut ctrl+k ctrl+s` |
| `key_down <chord>` (`down`) | `key_down` | **Presse et maintient** (modificateur seul autorisé : `down ctrl`) |
| `key_up <chord>` (`up`) | `key_up` | Relâche l'accord indiqué |
| `release_all` (`release`) | `release_all` | Relâche toutes les touches **et boutons souris** |
| `move <dx> <dy>` | `mouse_move` | Déplacement souris **relatif** (déplace un bouton maintenu → glisser) |
| `moveto <x> <y>` | — | Déplacement souris **absolu** (0..32767) |
| `click [button] [count] [mods]` | `mouse_click` | Clic ; `count` = répétitions (1..9), `mods` tenus pendant le clic. Ex. `click left 2`, `click right ctrl+shift` |
| `mouse_down [button]` (`mdown`) | `mouse_down` | **Presse et maintient** un bouton souris |
| `mouse_up [button]` (`mup`) | `mouse_up` | Relâche un bouton souris maintenu |
| `drag <dx> <dy> [button] [mods]` | `mouse_drag` | Presse le bouton, déplace en **relatif**, relâche. Ex. `drag 120 0 left` |
| `scroll <n> [mods]` | `mouse_scroll` | Molette (n signé) ; `mods` tenus (p. ex. `scroll -3 ctrl` pour zoomer) |
| `delay <ms>` (`sleep`) | wait step | Attend n millisecondes |
| `target <local\|remote>` | — | Où injecter : `local` = PC du contrôleur, `remote` = l'autre PC (défaut **remote**) |
| `# ...` | — | Commentaire (ignoré) |

**Boutons** : `left` (défaut), `right`, `middle`.
**Modificateurs** : `ctrl`/`primary`, `shift`, `alt`, `gui`/`win`/`cmd`/`super`,
combinables par `+` (`ctrl+shift`). `primary` = Ctrl ici (cibles PC ;
contrairement à `remote-hid` il n'y a pas de détection d'OS côté carte).

Les tokens de `click`/`drag` (bouton, count, modificateurs) sont acceptés **dans
n'importe quel ordre**. Les maintiens (`key_down`/`key_up`, `mouse_down`/`mouse_up`)
persistent **à travers** les steps suivants — p. ex. `mouse_down` puis plusieurs
`move` compose un glisser manuel — d'où l'importance de terminer par `release_all`.

### Exemple de séquence

```
target remote
shortcut ctrl+k ctrl+s      # raccourci multi-accords (style VS Code)
key_down ctrl
click left 2                # double-clic ctrl maintenu
key_up ctrl
type echo controlled from A
key enter
delay 500
moveto 16000 12000
drag 120 0 left             # glisser 120px vers la droite, bouton gauche
scroll -3 ctrl              # zoom arrière
release_all
```

## 3b. Plan de contrôle (`/commandes`)

Faute de serveur MCP (le Pico est un périphérique USB, pas un hôte), le port COM
est **auto-descriptif** : les commandes préfixées par `/` n'injectent **jamais**
rien et répondent toujours en local (même file pleine).

| Commande | Effet |
|---|---|
| `/help` (`/?`) | Référence lisible des commandes (le « contrat d'usage ») |
| `/contract` | Grammaire compacte **parsable** : une ligne `contract <N>` puis N lignes, une par verbe |
| `/status` | Instantané : `target`, `queued` (steps en file), `held_mod`/`held_keys`/`held_btn` (état tenu), `dropped` (lignes refusées cumulées) |
| `/version` | `DeskHop-inject <n> fw=<version>` (`n` = protocole : 2 depuis `/bootsel`, 3 depuis `/humanize`, 4 depuis `/output`, 5 depuis `/led`) |
| `/output a\|b\|toggle` | Change la sortie active (clavier/souris physiques), comme le raccourci Arrêt défil ×2 + F1/F2/F3 ; appliqué sur core1 en ~10 ms (`output=` dans `/status`) ; `err switch locked` si le verrou (Ctrl droit + L) est actif |
| `/led output\|short\|long\|status\|off\|activity` | Mode de la LED des **deux** cartes, enregistré en flash (champ 84 de la webconfig) ; `activity` : la LED d'une carte est allumée fixe quand elle a le focus (sortie active), éteinte sinon, et clignote vite (10 Hz) tant que des rapports HID partent vers son PC (saisie locale, autre carte ou injection), ce qui montre quel PC travaille. A s'applique en ~10 ms et B suit par l'UART (`SET_VAL` puis `SAVE_CONFIG`, comme la webconfig). Refusé si le lien est coupé (`err led: link down …`) ou pendant une recopie firmware dans un sens ou l'autre (`err led: firmware copy …`). `led=` dans `/status` (carte A). Quel que soit le mode, après `LED_DARK_AFTER_S` (30 min, `user_config.h`) sans clavier ni souris physiques sur l'une ou l'autre carte, les LED des deux cartes restent éteintes (« pièce noire », pas une veille) ; la première touche ou le premier mouvement de souris les rallume, l'injection COM ne compte pas |
| `/humanize on\|off` | Rythmes humains et trajectoires courbes (**on** par défaut, voir §4b) ; `off` = cadence fixe historique |
| `/bootsel [code]` | Redémarre A dans le bootloader USB, en deux temps (voir §1) |
| `/abort` | **Arrêt d'urgence** : vide la file (même un `delay` en cours) et relâche immédiatement toutes les touches et tous les boutons sur **les deux** PC (réessayé tant que les files sont pleines) |

> **`ok` = mis en file, pas « exécuté ».** Une séquence longue se joue à
> ~250 rapports/s. Pour savoir quand c'est terminé, *poll* `/status` jusqu'à
> `queued=0`. `dropped` qui augmente = file saturée (ralentir) ou ligne trop longue.

| `/log on` / `/log off` | (Dé)abonne le **flux d'événements** (ci-dessous). Off par défaut |

```
/status
status target=remote queued=12 held_mod=0x01 held_keys=0 held_btn=0x01 dropped=0 \
       log=on board=a output=a pc_a=up pc_b=up kbd=up mouse=up link=up ver=7997 peer_ver=7997 \
       humanize=on led=activity
```

Champs de présence de `/status` :
- `board` : rôle de la carte contrôleur (a/b) ; `output` : sortie active (clavier/souris physiques).
- `pc_a` / `pc_b` : `up`/`down` = PC présent sur ce port ; `?` = port de l'**autre** carte alors que le lien est coupé (inconnu).
- `kbd` / `mouse` : un clavier/une souris est branché **en entrée** (sur l'une ou l'autre carte).
- `link` : heartbeat de l'autre carte frais (`up`) ou non (`down`).
- `led` : mode de la LED de la carte A (`/led`) ; B reçoit le même à chaque `/led`.
- `ver` / `peer_ver` : version du firmware de cette carte et de l'autre (heartbeat, 0 = inconnue).
- `humanize` : `on`/`off` (§4b). `queued` compte aussi le `move`/`scroll` en cours d'émission.

### Flux d'événements (`/log on`)

Lignes `evt ...` **asynchrones** (préfixe `evt`, à dispatcher à part de `ok`/`err`).
`/log on` renvoie d'abord un instantané complet, puis une ligne à chaque changement :

```
evt switch output=a        # le clavier/souris physique bascule vers A (ou B)
evt pc port=b state=up     # un PC apparaît/disparaît sur un port (up|down|unknown)
evt kbd state=down         # clavier débranché de l'entrée
evt mouse state=up
evt link state=down        # on a perdu le heartbeat de l'autre carte
```

`state=unknown` pour un `evt pc` = port de l'**autre** carte alors que le lien est
coupé — exactement le `?` de `/status` (jamais confondu avec un `down` avéré).

> **Présence des deux ports.** Chaque carte connaît directement **son** côté (son
> PC + le clavier/souris branchés sur elle) et apprend l'autre côté via le
> **heartbeat (1 Hz)** étendu. Donc : détection d'un (dé)branchage en ~1 s ;
> quand `link=down`, le port d'en face est `?` (inconnu). Les deux cartes doivent
> tourner cette version du firmware (sinon le port d'en face reste vu `down`).

## 4. Fonctionnement technique

- **Parser pur** (`src/inject.c`, testé) : transforme une ligne en `inject_cmd_t`
  (tables ASCII→HID et noms de touches incluses). Aucune dépendance matérielle.
- **Exécuteur** (`src/inject_exec.c`, compilé seulement sous `DH_INJECT`) :
  - `tud_cdc_rx_cb` accumule les octets du COM en lignes ;
  - chaque ligne est parsée puis **étendue** en *steps* bas niveau poussés dans
    une file (anneau de 256) ; l'état des touches tenues est suivi pour émettre
    des rapports HID **absolus** corrects (`key_down`/`key_up`/`release_all`) ;
  - `inject_task` (core0) émet un step par tic, en respectant un espacement
    inter-step (~4 ms) et les steps `delay`.
- **Cible** : `local` → file HID locale (`queue_kbd_report`/`queue_mouse_report`) ;
  `remote` → `KEYBOARD_REPORT_MSG` / `MOUSE_REPORT_MSG` sur l'UART, injectés par
  la carte d'en face. L'injection ignore la sortie active (on vise un PC précis).

## 4b. Humanisation (STORY-52)

Activée par défaut (`/humanize off` pour la cadence fixe, ex. tests ou action au
pixel près). Modèles et paramètres repris de `remote-hid` (`firmware/lib/rhcore`,
REQ-HUM-*), dans `src/humanize.c` (pur, testé sur l'hôte : `tests/test_humanize.c`).
Mêmes touches, mêmes boutons, même déplacement total : seuls les temps et la
trajectoire changent.

| Commande | Comportement |
|---|---|
| `type` | Appui 95 ± 25 ms (40..220) ; intervalle appui→appui lognormal (médiane 150 ms, σ 0,30) pondéré par la paire de touches QWERTY (même doigt 1,55 + 0,14·d², même main 1,00 + 0,06·d^1,5, mains alternées 0,80 + 0,02·d) ; pause après espace 60..200 ms, après ponctuation 120..400 ms, réflexion 1,5 % (400..1100 ms). Continu d'une ligne `type` à la suivante |
| `key`, `shortcut` | Modificateurs pressés 30..90 ms avant la touche, relâchés 20..70 ms après ; touche tenue 95 ± 25 ms ; 40..160 ms entre accords |
| `move`, `drag` | Durée de Fitts 90 + 140·log2(d/20 + 1) ms ± 13 % ; Bézier courbe, profil de vitesse lognormal (pic vers 40 %) ; sous-mouvement principal à ~94 %, correction à jerk minimal après 70..220 ms (10 % : deux corrections) ; tremblement 8..12 Hz (0,3..0,8 px, nul aux extrémités) ; un rapport toutes les 8 ms. La somme des rapports vaut exactement `dx, dy`, et **chaque axe n'avance que vers la cible** (pas de dépassement, courbe dans le rectangle départ/cible) : au bord de l'écran, le curseur finit au même endroit qu'avec un seul rapport, donc un grand `move` vers un coin y arrive toujours. Un `move` sur un seul axe reste droit |
| `click` | Appui lognormal par bouton (gauche 85, droit 105, milieu 120 ms ; 48..300) ; 80..160 ms entre clics d'un double-clic |
| `scroll` | Cran par cran, rafales de 3..6 (40 ms médian entre crans), 120..300 ms entre rafales |
| toutes | 40..160 ms avant chaque action, 150..450 ms quand on passe du clavier à la souris |

Inchangés : `moveto` (position absolue, le point de départ est inconnu),
`key_down`/`key_up`, `mouse_down`/`mouse_up`, `delay` (exact), `release_all`.
Un `move`/`scroll` occupe **un** slot de la file et est émis tic par tic ;
`/abort` l'arrête au tic suivant. Pas de fautes de frappe (`remote-hid` les
désactive par défaut). Graine aléatoire neuve à chaque ligne (`get_rand_32`).
Durées typiques : 500 px ≈ 0,8..1,2 s, 47 caractères ≈ 7..10 s.

## 5. Limites

- **Layout US** pour `type` (les caractères sans touche US sont ignorés).
  Comme `remote-hid`, un vrai support multi-layout serait une évolution.
- Les **maintiens** non relâchés restent actifs : terminer par `release_all`.
  En cas de problème (file bloquée, touche coincée), `/abort` relâche tout tout
  de suite, sans attendre la file.
- L'état tenu (`key_down`, `mouse_down`) ne vaut que pour **une** cible :
  `target` vers l'autre PC relâche d'abord ce qui est tenu sur l'ancienne cible.
- Un **changement de sortie** (raccourci ou souris au bord) relâche le **clavier**
  sur les deux PC : l'injecteur oublie alors aussi ses touches tenues
  (`held_mod`/`held_keys` à 0 dans `/status`). Les boutons souris injectés ne
  sont pas relâchés par un changement de sortie et restent dans `held_btn` :
  `release_all` ou `/abort` les relâchent.
- `delay` est limité à **60 000 ms** par ligne (au-delà : `err`) ; enchaîner
  plusieurs `delay` pour attendre plus longtemps.
- Un mot trop long pour son champ (verbe, nombre, accord) rend toute la ligne
  invalide (`err`) au lieu d'être tronqué en une autre commande.
- Fermer le port (DTR retombe) oublie la ligne à moitié reçue et coupe `/log`.
- **Routage strict** ([KEY_ROUTING.md](KEY_ROUTING.md)) : une commande qui
  presserait une touche ou un modificateur réservé au PC qui n'est pas la cible est
  refusée en entier, sans rien mettre en file : `err pinned: a key or modifier is reserved to the other PC`.
- Réponses `ok` sans effet : un 7ᵉ `key_down` au-delà de six touches tenues est
  ignoré (limite du rapport HID), et `type` saute les caractères sans touche US
  (tabulation, accents).
- **Humanisation globale** (§4b) : `/humanize on|off` vaut pour toute la carte ;
  pas encore d'options par commande comme `remote-hid` (`precise`, `speed`,
  `mode`, `typos`).
- Pas de `mouse_path` (liste de points lissée) : approximable par des `move`
  successifs. Évolution possible, alignée sur `remote-hid`.
- L'injection partage l'état clavier/souris avec la frappe réelle : éviter
  d'injecter pendant que le vrai clavier/souris contrôle la même cible.
- Les rapports émis sont **absolus** (état complet). Conséquence : `type`/`key`
  d'une touche déjà **maintenue** par un `key_down` ne génère pas de nouvelle
  frappe (l'état ne change pas). Relâcher d'abord (`key_up`/`release_all`).
- Une ligne trop longue, ou une ligne reçue alors que la file est saturée, est
  **refusée** (`err`) plutôt que tronquée (aucune touche ne reste coincée) ; la
  retaper une fois la file vidée. Longueur max d'un `type` : 47 caractères.
- Coordonnées validées : `move`/`drag` ±32767, `moveto` 0..32767, `scroll`
  ±127 (hors plage → `err`, jamais de débordement/inversion).

## 6. Fichiers

| Fichier | Rôle |
|---|---|
| `src/inject.c` / `src/include/inject.h` | Parser pur + tables ASCII/HID |
| `src/inject_exec.c` | CDC RX, file de steps, état tenu, `/abort`, émission locale/UART (sous `DH_INJECT`) |
| `src/handlers.c` | Changement de sortie → `inject_note_output_switch()` |
| `src/usb_descriptors.c`, `src/include/tusb_config.h` | CDC compilé via `DH_HAS_CDC` (= `DH_DEBUG` ou `DH_INJECT`, mutuellement exclusifs), servi seulement si `cdc_enabled` |
| `src/setup.c` | `cdc_permitted()` : double sonde du rôle (A confirmé) avant `tud_init()` |
| `src/main.c`, `src/include/tasks.h` | Tâche `inject_task` (core0, sous `DH_INJECT`) |
| `CMakeLists.txt` | Option `DH_INJECT` |
| `src/humanize.c` / `src/include/humanize.h` | Modèles humains (temps clavier/clic, trajectoires, molette), pur |
| `tests/test_inject.c` | Tests du parser (hôte, `cd tests && make`) |
| `tests/test_humanize.c` | Tests des modèles humains (bornes, médianes, somme exacte des trajectoires) |
