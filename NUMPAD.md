# Pavé numérique réservé au PC A

Le PC A pilote le PC B par l'injection sur port COM (voir
[COM_INJECTION.md](COM_INJECTION.md)). Avec ce réglage, la droite du clavier
devient une **zone de commande pour le PC A** : **le pavé numérique et Ctrl
droit vont toujours au PC A**, même quand la sortie active est B. Tout le reste
du clavier suit la sortie active et garde un usage naturel.

Exemple : on tape du texte sur B, et Ctrl droit + pavé numérique déclenche sur A
des raccourcis ou des scripts qui injectent vers B.

```
                     sortie active = B
  Clavier ──► carte du clavier ──┬── pavé numérique + Ctrl droit ──────────► PC A
                                 └── tout le reste (modificateurs compris) ─► PC B
```

Quand la sortie active est A, rien ne change : tout le clavier va à A.

## Touches concernées

Les 17 touches du pavé d'un clavier 105 touches : Verr Num, `÷`, `×`, `−`, `+`,
Entr, `0` à `9` et le point décimal (usages HID `0x53` à `0x63`). S'y ajoutent
`=` et `,` du pavé, présents sur certains claviers (`0x67`, `0x85`, `0x86`).

Les touches qui ressemblent au pavé mais n'en font pas partie restent sur la
sortie active : la rangée de chiffres, Entrée principale, les flèches, et la
touche `< >` à côté du Maj gauche des claviers ISO (`0x64`).

## Modificateurs

- **Ctrl droit** va toujours à A, seul ou avec n'importe quelle touche, et B ne le
  voit jamais : Ctrl droit + Pavé 1 est un raccourci sur A. Ctrl droit + C ne fait
  donc pas un copier sur B : A reçoit Ctrl droit et B reçoit un « c ». Pour les
  raccourcis de B, il faut utiliser Ctrl gauche.
- **Tous les autres modificateurs** (Ctrl gauche, Maj, Alt, Alt Car, Windows)
  restent sur B, même tenus avec une touche du pavé : la partie gauche ne presse
  jamais rien sur A. Maj + Pavé 1 envoie donc Pavé 1 seul à A.

## Réglage

Activé par défaut, à la compilation :

```c
// src/include/user_config.h
#define NUMPAD_TO_OUTPUT_A 1   // 1 = pavé toujours vers A ; 0 = comportement d'origine
```

**Ctrl droit + Verr Num** active ou coupe le réglage pendant l'utilisation (la LED
de la carte clignote). Ce choix n'est pas enregistré : au redémarrage, la carte revient
à `NUMPAD_TO_OUTPUT_A`. Ce n'est pas dans la page de configuration web, pour ne
pas changer le format de la configuration en flash (un changement de version
remettrait tous les réglages à leurs valeurs par défaut).

Le raccourci est reconnu par la carte où le clavier est branché, qui transmet le
nouvel état à l'autre carte : les deux cartes appliquent toujours le même
réglage. Si une seule carte redémarre, elle repart sur `NUMPAD_TO_OUTPUT_A` ;
appuyer deux fois sur le raccourci réaligne les deux cartes.

Ctrl droit + Verr Num est capturé par la carte et n'arrive à aucun des deux PC
(Verr Num n'est pas basculé). Il agit une fois par appui : tant que Verr Num reste
enfoncé, il est retenu, et une touche du pavé tapée entre-temps passe normalement
sans rebasculer le réglage. Verr Num seul fonctionne normalement.

Les raccourcis de la carte qui utilisent Ctrl droit (Ctrl droit + K, Ctrl droit +
L, Ctrl droit + Alt droit) fonctionnent toujours : la carte les reconnaît avant
de répartir les touches.

## Fonctionnement technique

`send_key()` (`src/keyboard.c`) part de l'état combiné des claviers branchés sur
la carte.

- **Sortie active A**, ou réglage coupé : le rapport entier part vers la sortie
  active, comme avant.
- **Sortie active B** : `numpad_route()` (`src/numpad.c`) coupe le rapport en
  deux et ne renvoie à chaque PC sa part que si elle a changé :
  - la part de A (pavé + Ctrl droit) part si l'une de ces touches est tenue, ou
    vient d'être relâchée (un dernier rapport pour la relâcher) : taper sur B
    n'envoie rien à A ;
  - le reste part vers B seulement s'il a changé : une touche du pavé n'écrase
    pas l'état de B, que partage l'injection COM depuis A (un `key_down shift`
    injecté par un script lancé au pavé reste tenu).

Chaque part va en local si la sortie est le PC de cette carte, sinon à l'autre
carte par l'UART. Le clavier peut être branché sur l'une ou l'autre carte.

La carte qui **reçoit** un rapport par l'UART le combine avec **sa propre part**
de ses claviers locaux (`combine_kbd_states_for_pc`) : sur A, seulement le pavé
et Ctrl droit ; sur B, seulement le reste. Sans cela, un clavier branché sur la
carte qui reçoit enverrait tout son état à son PC : Ctrl droit + Pavé 1 tenus
sur le clavier de B partiraient vers B avec le texte injecté depuis A, et une
lettre tenue sur un clavier de A resterait bloquée sur le PC A.

Au changement de sortie, les deux cartes relâchent toutes les touches
(`release_all_keys`), ce qui remet aussi à zéro le suivi de ce qui a été envoyé
à chaque PC.

## Limites

- **Voyants du clavier** : ils suivent la sortie active. Sur B, le voyant Verr
  Num montre l'état de B, pas celui de A, alors que la touche Verr Num agit sur A.
  Si Verr Num est désactivé sur A, les touches du pavé y arrivent comme flèches,
  Origine, Fin… : appuyer sur Verr Num depuis B le réactive sur A.
- **Fenêtre de A** : les touches du pavé arrivent dans la fenêtre qui a le focus
  sur A.
- **Deux claviers** (un par carte) : chaque clavier suit le même partage, et
  chaque PC ne reçoit que sa part de chacun d'eux.

## Tests

`tests/test_numpad.c` (compilé sur la machine hôte, `cd tests && make`) vérifie
l'appartenance au pavé, la répartition des touches et des modificateurs, et des
séquences de routage : appui puis relâchement, frappe sur B, Ctrl droit tenu
autour d'une touche du pavé, B mis à jour seulement quand sa part change,
changement de sortie.

## Fichiers

| Fichier | Rôle |
|---|---|
| `src/numpad.c`, `src/include/numpad.h` | Fonctions pures : touche du pavé, répartition d'un rapport, envoi à A ou non |
| `src/keyboard.c` | `send_key()` : routage des deux parts ; `combine_kbd_states_for_pc()` ; verrou de Ctrl droit + Verr Num |
| `src/handlers.c` | `numpad_to_a_hotkey_handler` (bascule, relâche A, prévient l'autre carte), `handle_numpad_to_a_msg`, rapport reçu combiné avec la part locale |
| `src/include/protocol.h`, `src/uart.c` | Message `NUMPAD_TO_A_MSG` (synchronisation du réglage) |
| `src/usb.c` | `GET_REPORT` du PC : même part que les rapports envoyés |
| `src/include/structs.h` | `numpad_to_a`, `numpad_route`, verrou du raccourci dans `device_t` |
| `src/include/user_config.h` | `NUMPAD_TO_OUTPUT_A` |
| `src/setup.c` | Valeur de départ du réglage |
