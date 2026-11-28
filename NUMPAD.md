# Pavé numérique réservé au PC A

Le PC A pilote le PC B par l'injection sur port COM (voir
[COM_INJECTION.md](COM_INJECTION.md)). Avec ce réglage, **les touches du pavé
numérique vont toujours au PC A**, même quand la sortie active est B. Le reste du
clavier suit la sortie active, comme avant.

Exemple : on tape du texte sur B, et le pavé numérique déclenche sur A des
raccourcis ou des scripts qui injectent vers B.

```
                     sortie active = B
  Clavier ──► carte du clavier ──┬── touches du pavé (+ modificateurs tenus) ──► PC A
                                 └── toutes les autres touches ───────────────► PC B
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

- **Avec une touche du pavé**, les modificateurs tenus (Ctrl, Maj, Alt, Windows)
  partent aussi vers A : Ctrl + Pavé 1 arrive sur A comme un raccourci.
- **Seuls**, ils restent sur la sortie active : taper Ctrl+C sur B n'appuie jamais
  un Ctrl ou une touche Windows isolés sur A.
- Un modificateur tenu reste aussi appuyé sur B pendant ce temps (il est
  physiquement tenu). Un appui puis relâchement isolé de Windows peut donc ouvrir
  le menu Démarrer de B.

## Réglage

Activé par défaut, à la compilation :

```c
// src/include/user_config.h
#define NUMPAD_TO_OUTPUT_A 1   // 1 = pavé toujours vers A ; 0 = comportement d'origine
```

**Ctrl droit + N** active ou coupe le réglage pendant l'utilisation (la LED de la
carte clignote). Ce choix n'est pas enregistré : au redémarrage, la carte revient
à `NUMPAD_TO_OUTPUT_A`. Ce n'est pas dans la page de configuration web, pour ne
pas changer le format de la configuration en flash (un changement de version
remettrait tous les réglages à leurs valeurs par défaut).

Le raccourci agit sur la carte où le clavier est branché, puisque c'est elle qui
répartit les touches.

Ctrl droit + N est capturé par la carte et n'arrive à aucun des deux PC, même
avec d'autres modificateurs : Ctrl droit + Maj + N (nouvelle fenêtre privée)
non plus. Ctrl gauche + N passe normalement.

## Fonctionnement technique

`send_key()` (`src/keyboard.c`) reçoit l'état combiné du clavier à chaque
rapport.

- **Sortie active A**, ou réglage coupé : le rapport entier part vers la sortie
  active, comme avant.
- **Sortie active B** : `numpad_route()` (`src/numpad.c`) coupe le rapport en
  deux. Le reste part vers B. La partie pavé part vers A seulement si une touche
  du pavé est tenue, ou vient d'être relâchée (un dernier rapport pour la
  relâcher) : taper sur B n'envoie rien à A.

Chaque partie va en local si la sortie est le PC de cette carte, sinon à l'autre
carte par l'UART. La carte qui reçoit n'a besoin d'aucune modification : elle
injecte déjà tout rapport clavier reçu. Le clavier peut donc être branché sur
l'une ou l'autre carte.

Au changement de sortie, les deux cartes relâchent toutes les touches
(`release_all_keys`), ce qui remet aussi à zéro le suivi des touches du pavé
tenues sur A.

## Limites

- **Voyants du clavier** : ils suivent la sortie active. Sur B, le voyant Verr
  Num montre l'état de B, pas celui de A, alors que la touche Verr Num agit sur A.
  Si Verr Num est désactivé sur A, les touches du pavé y arrivent comme flèches,
  Origine, Fin… : appuyer sur Verr Num depuis B le réactive sur A.
- **Fenêtre de A** : les touches du pavé arrivent dans la fenêtre qui a le focus
  sur A.
- **Deux claviers** : l'état des claviers est combiné (`combine_kbd_states`) ; le
  pavé d'un second clavier branché sur l'autre carte suit le même partage.

## Tests

`tests/test_numpad.c` (compilé sur la machine hôte, `cd tests && make`) vérifie
l'appartenance au pavé, la répartition des touches et des modificateurs, et des
séquences de routage : appui puis relâchement, frappe sur B, Ctrl tenu autour
d'une touche du pavé, changement de sortie.

## Fichiers

| Fichier | Rôle |
|---|---|
| `src/numpad.c`, `src/include/numpad.h` | Fonctions pures : touche du pavé, répartition d'un rapport, envoi à A ou non |
| `src/keyboard.c` | `send_key()` : routage des deux parties ; raccourci Ctrl droit + N |
| `src/handlers.c` | `numpad_to_a_hotkey_handler` : bascule, relâche le pavé sur A si besoin |
| `src/include/structs.h` | `numpad_to_a`, `numpad_down_on_a` dans `device_t` |
| `src/include/user_config.h` | `NUMPAD_TO_OUTPUT_A` |
| `src/setup.c` | Valeur de départ du réglage |
