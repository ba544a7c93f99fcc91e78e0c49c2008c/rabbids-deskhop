# Routage des touches : touches réservées à un PC

Certaines touches vont **toujours au même PC**, quelle que soit la sortie active.
Les règles sont dans le fichier [`key_routing.conf`](key_routing.conf), à la
racine du dépôt, lu **à la compilation**.

Par défaut, la droite du clavier est une **zone de commande pour le PC A**, qui
pilote le PC B par l'injection sur port COM (voir
[COM_INJECTION.md](COM_INJECTION.md)) : **le pavé numérique et Ctrl droit vont
toujours au PC A**, même quand la sortie active est B. Tout le reste du clavier
suit la sortie active et garde un usage naturel.

Exemple : on tape du texte sur B, et Ctrl droit + pavé numérique déclenche sur A
des raccourcis ou des scripts qui injectent vers B.

```
                     sortie active = B
  Clavier ──► carte du clavier ──┬── touches réservées à A (pavé + Ctrl droit) ──► PC A
                                 └── tout le reste (modificateurs compris) ─────► PC B
```

Quand la sortie active est A, les touches réservées à A y vont de toute façon :
tout le clavier va à A. Inversement, les touches réservées à **B** (`to_b`, vide
par défaut) vont à B même quand A est actif.

## Le fichier de règles

```ini
# key_routing.conf
enabled: on                    # règles actives au démarrage (on / off)
to_a: keypad right_ctrl        # toujours vers A, même quand B est actif
to_b:                          # toujours vers B, même quand A est actif
toggle: right_ctrl+num_lock    # raccourci qui active / coupe les règles (ou none)
```

- **Une ligne = `règle: valeurs`**, valeurs séparées par des espaces ; `#` commence
  un commentaire. Les quatre règles sont facultatives (par défaut : `enabled: on`,
  listes vides, pas de raccourci).
- **Noms de touches** : `a`..`z`, `0`..`9`, `f1`..`f24`, `enter`, `esc`, `space`,
  `tab`, `backspace`, `insert`, `delete`, `home`, `end`, `page_up`, `page_down`,
  `up`, `down`, `left`, `right`, `print_screen`, `scroll_lock`, `pause`,
  `caps_lock`, `num_lock`, `menu`, `kp_0`..`kp_9`, `kp_divide`, `kp_multiply`,
  `kp_minus`, `kp_plus`, `kp_enter`, `kp_period`, `kp_equal`, `kp_comma`,
  `non_us_backslash` (la touche `< >` des claviers ISO)… La liste complète est
  dans `misc/key_routing/gen_key_routing.py`. Un code HID brut est accepté
  (`0x68` = F13).
- **Groupe** `keypad` : les 17 touches du pavé d'un clavier 105 touches (Verr Num,
  `÷`, `×`, `−`, `+`, Entr, `0` à `9`, point décimal : `0x53` à `0x63`), plus `=` et
  `,` du pavé de certains claviers (`0x67`, `0x85`, `0x86`). La rangée de chiffres,
  Entrée principale, les flèches et la touche `< >` n'en font pas partie.
- **Modificateurs** : `left_ctrl`, `right_ctrl`, `left_shift`, `right_shift`,
  `left_alt`, `right_alt` (= `altgr`), `left_gui`, `right_gui` (touches Windows).
- **`toggle`** : des modificateurs et **une** touche joints par `+`
  (`right_ctrl+num_lock`), ou `none`.

**Contrôles à la compilation** (`misc/key_routing/gen_key_routing.py`, lancé par
CMake) : un nom inconnu, une touche dans les deux listes, une règle en double ou
un raccourci sans touche **arrêtent la compilation** avec le fichier et le numéro
de ligne :

```
CMake Error at misc/key_routing/KeyRouting.cmake:17 (message):
  Key routing rules: key_routing.conf:2: unknown key 'foo' (see the list at the top of key_routing.conf)
```

Modifier `key_routing.conf` relance la génération au build suivant. Un autre
fichier : `cmake -DDH_KEY_ROUTING=/chemin/regles.conf -S . -B build`.

**À flasher sur les deux cartes** : la carte qui reçoit un rapport par l'UART
applique aussi les règles à son propre clavier (voir plus bas).

## Modificateurs

Un modificateur suit sa règle comme une touche :

- **Ctrl droit** (dans `to_a` par défaut) va toujours à A, seul ou avec n'importe
  quelle touche, et B ne le voit jamais : Ctrl droit + Pavé 1 est un raccourci sur
  A. Ctrl droit + C ne fait donc pas un copier sur B : A reçoit Ctrl droit et B
  reçoit un « c ». Pour les raccourcis de B, il faut utiliser Ctrl gauche.
- **Les modificateurs absents des règles** (Ctrl gauche, Maj, Alt, Alt Car,
  Windows par défaut) restent sur la sortie active, même tenus avec une touche
  réservée : la partie gauche ne presse jamais rien sur l'autre PC. Maj + Pavé 1
  envoie donc Pavé 1 seul à A.

## Activer ou couper les règles

`enabled` choisit l'état au démarrage. Le raccourci **`toggle`** (Ctrl droit +
Verr Num par défaut) active ou coupe les règles pendant l'utilisation, et la LED
de la carte clignote. Ce choix n'est pas enregistré : au redémarrage, la carte
revient à `enabled`. Ce n'est pas dans la page de configuration web, pour ne pas
changer le format de la configuration en flash (un changement de version
remettrait tous les réglages à leurs valeurs par défaut).

Le raccourci est reconnu par la carte où le clavier est branché, qui transmet le
nouvel état à l'autre carte : les deux cartes appliquent toujours le même
réglage. Si une seule carte redémarre, elle repart sur `enabled` ; appuyer deux
fois sur le raccourci réaligne les deux cartes.

Le raccourci est capturé par la carte et n'arrive à aucun des deux PC (Verr Num
n'est pas basculé). Il agit une fois par appui : tant que sa touche reste
enfoncée, elle est retenue, et une touche réservée tapée entre-temps passe
normalement sans rebasculer le réglage. Verr Num seul fonctionne normalement.

Les raccourcis de la carte qui utilisent Ctrl droit (Ctrl droit + K, Ctrl droit +
L, Ctrl droit + Alt droit) fonctionnent toujours : la carte les reconnaît avant
de répartir les touches.

## Fonctionnement technique

Les règles sont compilées en deux tables de 256 bits (une par sortie) et deux
masques de modificateurs (`key_routing_config.h`, généré dans le dossier de
build). `send_key()` (`src/keyboard.c`) part de l'état combiné des claviers
branchés sur la carte.

- **Rien n'est réservé à la sortie inactive**, ou règles coupées : le rapport
  entier part vers la sortie active, comme dans DeskHop d'origine.
- **Sinon** : `route_step()` (`src/key_routing.c`) coupe le rapport en deux et ne
  renvoie à chaque PC sa part que si elle a changé :
  - la part de la sortie inactive (ses touches réservées) part si l'une de ces
    touches est tenue, ou vient d'être relâchée (un dernier rapport pour la
    relâcher) : taper sur le PC actif n'envoie rien à l'autre ;
  - le reste part vers le PC actif seulement s'il a changé : une touche réservée
    n'écrase pas l'état du PC actif, que partage l'injection COM (un
    `key_down shift` injecté par un script lancé au pavé reste tenu).

Chaque part va en local si la sortie est le PC de cette carte, sinon à l'autre
carte par l'UART. Le clavier peut être branché sur l'une ou l'autre carte.

La carte qui **reçoit** un rapport par l'UART le combine avec **sa propre part**
de ses claviers locaux (`combine_kbd_states_for_pc`) : sur la sortie inactive,
seulement ses touches réservées ; sur la sortie active, seulement le reste. Sans
cela, un clavier branché sur la carte qui reçoit enverrait tout son état à son
PC : Ctrl droit + Pavé 1 tenus sur le clavier de B partiraient vers B avec le
texte injecté depuis A, et une lettre tenue sur un clavier de A resterait bloquée
sur le PC A.

Au changement de sortie, les deux cartes relâchent toutes les touches
(`release_all_keys`), ce qui remet aussi à zéro le suivi de ce qui a été envoyé
à chaque PC.

## Limites

- **Voyants du clavier** : ils suivent la sortie active. Avec les règles par
  défaut, sur B, le voyant Verr Num montre l'état de B, pas celui de A, alors que
  la touche Verr Num agit sur A. Si Verr Num est désactivé sur A, les touches du
  pavé y arrivent comme flèches, Origine, Fin… : appuyer sur Verr Num depuis B le
  réactive sur A.
- **Fenêtre du PC** : les touches réservées arrivent dans la fenêtre qui a le
  focus sur ce PC.
- **Deux claviers** (un par carte) : chaque clavier suit les mêmes règles, et
  chaque PC ne reçoit que sa part de chacun d'eux.
- **Touches de la carte** : la touche leader et les sélecteurs (Arrêt défil, F1,
  F2, F3 par défaut) et les raccourcis de la carte sont reconnus avant le
  routage ; les réserver à un PC ne change pas leur rôle.

## Tests

`cd tests && make` :

- `tests/test_key_routing.c` (compilé sur la machine hôte, avec l'en-tête généré
  depuis le vrai `key_routing.conf`) vérifie que les règles par défaut donnent
  exactement le pavé + Ctrl droit vers A, la répartition des touches et des
  modificateurs, des règles vers B, et des séquences de routage : appui puis
  relâchement, frappe sur le PC actif, Ctrl droit tenu autour d'une touche du
  pavé, PC actif mis à jour seulement quand sa part change, changement de sortie.
- `tests/test_key_routing_gen.sh` vérifie le générateur : fichiers valides, et
  messages d'erreur avec le numéro de ligne.

## Fichiers

| Fichier | Rôle |
|---|---|
| `key_routing.conf` | Les règles (à modifier) |
| `misc/key_routing/gen_key_routing.py` | Lecture et contrôle des règles, génération de `key_routing_config.h` |
| `misc/key_routing/KeyRouting.cmake` | Lance le générateur à la configuration ; option `DH_KEY_ROUTING` |
| `src/key_routing.c`, `src/include/key_routing.h` | Fonctions pures : touche réservée, répartition d'un rapport, envoi à chaque PC ou non |
| `src/keyboard.c` | `send_key()` : routage des deux parts ; `combine_kbd_states_for_pc()` ; raccourci `toggle` et son verrou |
| `src/handlers.c` | `key_routing_hotkey_handler` (bascule, relâche l'autre PC, prévient l'autre carte), `handle_key_routing_msg`, rapport reçu combiné avec la part locale |
| `src/include/protocol.h`, `src/uart.c` | Message `KEY_ROUTING_MSG` (synchronisation du réglage) |
| `src/usb.c` | `GET_REPORT` du PC : même part que les rapports envoyés |
| `src/include/structs.h` | `routing_enabled`, `route`, verrou du raccourci dans `device_t` |
| `src/setup.c` | État au démarrage (`KEY_ROUTING_ENABLED`) |
