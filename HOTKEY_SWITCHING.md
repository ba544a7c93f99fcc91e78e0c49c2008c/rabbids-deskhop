# Basculement par hotkey, sans touche fantôme

Bascule des sorties **uniquement au clavier** (jamais par le bord de l'écran),
avec **aucune touche transmise au PC**. La méthode retenue est celle, éprouvée,
des KVM matériels (Aten & co) : **double-tap d'une touche morte, puis un
sélecteur**.

---

## 1. Les combinaisons

| Séquence (défaut) | Effet |
|---|---|
| **Scroll Lock, Scroll Lock, F1** | Va **toujours** sur A |
| **Scroll Lock, Scroll Lock, F2** | Va **toujours** sur B |
| **Scroll Lock, Scroll Lock, F3** | Toggle A↔B |

On tape Scroll Lock deux fois, puis, dans la fenêtre, on presse F1/F2/F3.

Configurable dans `src/include/user_config.h` :

```c
#define HOTKEY_LEADER_KEY           HID_KEY_SCROLL_LOCK
#define HOTKEY_SELECT_A             HID_KEY_F1
#define HOTKEY_SELECT_B             HID_KEY_F2
#define HOTKEY_SWITCH_TOGGLE        HID_KEY_F3
#define HOTKEY_LEADER_DOUBLE_TAP    1     // 1 = double-tap (standard KVM), 0 = simple tap
#define HOTKEY_LEADER_TAP_WINDOW_MS 400   // délai max entre l'appui du 1er tap et celui du 2e
#define HOTKEY_LEADER_TIMEOUT_MS    1500  // fenêtre pour presser le sélecteur
```

> **Pourquoi Scroll Lock + double-tap ?** Scroll Lock est la touche la moins
> utilisée sur un clavier PC et c'est une touche *morte* : la retenir ne coûte
> rien, et comme on l'avale son état n'est jamais basculé sur le PC. Le
> **double-tap** évite d'armer sur un appui accidentel — c'est exactement ce que
> font les KVM matériels depuis des décennies.
>
> **Clavier Apple** (pas de Scroll Lock) : mettre `HOTKEY_LEADER_KEY HID_KEY_F13`.
> DeskHop lit le clavier *physique*, pas l'OS.

**Choix du temps :** 1500 ms laisse le temps de presser le sélecteur sans se
presser (le `timeoutlen` de Vim pour les séquences est à 1000 ms ; même ordre de
grandeur). Une touche divergente annule immédiatement, donc cette durée n'impacte
que le cas « j'ai armé puis rien ».

---

## 2. Garantie « zéro octet » et fonctionnement

Machine à états pure dans `src/leader.c` (`leader_process`, testée par
`tests/test_leader.c`), appelée par `handle_output_leader` (`src/keyboard.c`) à
chaque rapport, **une par emplacement de clavier** (`local_kbd_states`, le même
découpage que l'état des touches) : le rapport d'un autre clavier ne peut ni
simuler un tap ni terminer une séquence, sauf si deux claviers partagent un
emplacement (cas déjà limité en amont pour l'état des touches) :

```
IDLE ──(tap Scroll Lock seul)──► FIRST_TAP ──(2e appui < 400 ms)──► ARMED
                                      │                                │
                                 (délai / autre touche)          (F1/F2/F3)──► bascule ──► IDLE
                                      ▼                                │
                                    IDLE                     (délai / autre touche) ──► IDLE
```

Le principe : les touches de la séquence sont **retirées des rapports** jusqu'à
leur relâchement, au lieu d'avaler des rapports entiers.

- Chaque tap du leader (y compris un 3ᵉ tap pendant que la séquence est armée,
  qui relance la fenêtre) est **retenu** : retiré de tous les
  rapports tant qu'il est enfoncé, **même au-delà de la fenêtre**. Scroll Lock
  n'atteint donc jamais le PC (son état n'y est jamais basculé).
- **Sélecteur** dans la fenêtre → bascule ; le sélecteur est retenu jusqu'à son
  relâchement. Une touche tapée juste après (avant d'avoir relâché F1) part
  normalement vers la **nouvelle** sortie : rien n'est perdu.
- **Touche divergente** (on tape autre chose, même en tenant encore le leader)
  → la séquence est abandonnée **immédiatement** et la touche part normalement.
- Les rapports d'une séquence partent quand même, sans les touches retenues : un
  relâchement qui arrive dans le même rapport que l'appui du leader atteint donc
  le PC (pas de touche qui se répète).
- **Expiration** : évaluée paresseusement au rapport suivant — pas de tâche
  périodique. Si on presse F1 après la fenêtre, il part au PC comme un F1 normal.
- **Verrou de bascule** (Ctrl droit + K) : le sélecteur est retenu mais rien ne
  bascule, et la LED ne clignote pas.
- Débrancher le clavier remet la séquence à zéro.

Les autres hotkeys (gaming, config, firmware…) passent toujours par la table
`hotkeys[]` classique et ne sont pas concernés.

---

## 3. Alternatives envisagées (avantages / inconvénients)

### A. Laisser fuiter un modificateur « inoffensif »
Combo classique (p. ex. Left Ctrl + touche) ; seule la touche de tête fuite.
- **+** Le plus simple, zéro latence.
- **−** Un modificateur part réellement → pas « zéro octet ».
- **Verdict** : rejeté (objectif = aucun octet).

### B. Accord à modificateurs de droite + F‑touche, sans buffering
Maintenir Right Ctrl + Right Shift puis F1/F2.
- **+** Simple ; la touche F ne part jamais.
- **−** Le premier modificateur appuyé fuite encore.
- **Verdict** : rejeté (fuite résiduelle de modificateur).

### C. Accord « gardé » avec buffering par sous‑ensemble (anciennement retenu)
Retenir tout préfixe d'un accord gardé (Right Ctrl + Right Shift + F…) jusqu'à
résolution.
- **+** Vrai zéro octet ; A/B dédiés + toggle.
- **−** Il faut **maintenir** l'accord (3 touches simultanées) — moins ergonomique.
- **−** Maintenir le préfixe avec la souris subit un court timeout.
- **−** Plus de code (détection de sous‑ensemble, tâche de flush).
- **Verdict** : remplacé par D, plus simple à faire et à utiliser.

### D. Double‑tap d'une touche morte + sélecteur — **CHOISI**
Le standard des KVM matériels (Aten…).
- **+** Vrai zéro octet (leader avalé, sélecteur avalé).
- **+** Éprouvé et familier ; geste simple en deux temps, **sans maintien**.
- **+** Le double‑tap évite l'armement accidentel.
- **+** Touche divergente → annulation immédiate, aucune gêne pour la frappe.
- **−** Deux appuis au lieu d'un (c'est précisément la protection anti‑accident).
- **−** Fenêtre de temps à régler (défaut 1500 ms), mais sans impact sur la frappe.

### Variante simple‑tap (non activée par défaut)
`HOTKEY_LEADER_DOUBLE_TAP 0` : un seul tap de Scroll Lock arme.
- **+** Un geste de moins.
- **−** Plus sensible à un appui accidentel de Scroll Lock (sans conséquence réelle
  car morte, mais pourrait armer inutilement).

---

## 4. Désactivation du basculement par le bord

```c
// src/include/user_config.h
#define SWITCH_HOTKEY_ONLY 1   // 1 = hotkey seul (pas de bord) ; 0 = comportement d'origine
```

`do_screen_switch()` (`src/mouse.c`) refuse alors de passer à **l'autre PC**
par le bord ; passer d'un écran à l'autre **d'un même PC** (`screen_count` > 1)
fonctionne toujours.

Réglage persistant (`config_t.switch_hotkey_only`, flash), absent de la page de
configuration web. La configuration est enregistrée en flash dès qu'une identité
USB est capturée : changer `SWITCH_HOTKEY_ONLY` puis reflasher **ne suffit pas**,
la valeur déjà en flash l'emporte. Effacer la configuration (Maj droit + F12 + D)
après le flash pour appliquer la nouvelle valeur.

---

## 5. Limites

- **Expiration paresseuse** : un leader armé puis laissé tel quel reste armé
  jusqu'au prochain appui (où l'expiration est vérifiée). Sans conséquence : le
  prochain sélecteur hors fenêtre part simplement au PC.

---

## 6. Fichiers concernés

| Fichier | Rôle |
|---|---|
| `src/leader.c`, `src/include/leader.h` | Machine à états pure `leader_process` (touches retenues jusqu'au relâchement) |
| `tests/test_leader.c` | Tests de la machine à états (hôte, `cd tests && make`) |
| `src/keyboard.c` | `handle_output_leader`, intégration dans `process_keyboard_report` (avant le stockage de l'état) |
| `src/include/structs.h` | État du leader dans `device_t`, un par clavier |
| `src/usb.c` | Remise à zéro de la séquence au débranchement |
| `src/include/user_config.h` | `HOTKEY_LEADER_*`, `HOTKEY_SELECT_A/B`, `SWITCH_HOTKEY_ONLY` |
| `src/handlers.c` | `select_output_a/b_hotkey_handler` |
| `src/mouse.c` | `do_screen_switch()` : pas de passage à l'autre PC si hotkey‑only |
| `src/defaults.c` | Valeur par défaut de `switch_hotkey_only` |

> Note : la version de config passe à 9 (commune avec la réplication d'identité
> USB) → réglages réinitialisés au premier démarrage après mise à jour.

---

## Bascule à la souris : double accord gauche + droit

**Gauche + droit ensemble, deux fois de suite** (comme le double-tap du leader) → **toggle A↔B**.
Un accord seul ne fait rien (pas de faux positif) ; les clics de l'accord ne sont **jamais
transmis** à aucun PC ; la bascule a lieu au relâchement du 2e accord (rien ne reste enfoncé).

Modèle : émulation du bouton du milieu de libinput (accord gauche + droit, 50 ms), fenêtre
portée à **100 ms**. Mesures sur le kiosque (2026-12-03, 31 accords, 47 clics) : écart gauche/droit
0–61 ms (81 ms au plus lors d'un 1er relevé) ; pause entre les 2 accords d'un double 90–530 ms,
accords isolés espacés d'au moins 1,1 s → fenêtre du double à 700 ms ; clics normaux de 60 à
290 ms, jamais chevauchés par l'autre bouton.

- Gauche ou droit enfoncé **seul** (aucun autre bouton) : appui **retenu** au plus 100 ms. L'autre
  bouton arrive dans la fenêtre → accord, avalé. Sinon l'appui part tel quel : au relâchement
  s'il est plus court (le clic est seulement décalé, jamais rallongé), à 100 ms sinon (tâche
  `mouse_chord_task`, 1 kHz, la souris immobile n'envoie plus de rapport).
- 2e accord commencé **≤ 700 ms** après la fin du 1er → bascule ; un clic entre les deux annule.
- Souris qui bouge de plus de 4 points (`MOUSE_CHORD_MOVE_FLUSH`) pendant qu'un appui est
  retenu : l'appui part **avant** le mouvement (un glisser rapide commence là où le bouton a été
  enfoncé ; le geste du menu circulaire aussi). Un accord se fait souris immobile ; 4 points
  absorbent les tremblements.
- Rapport de souris sans champ boutons : ce sont les boutons réellement enfoncés qui servent
  (pas ceux transmis, qu'un appui retenu rendrait faux → faux clic).
- Mouvements et autres boutons (milieu…) jamais retardés ; pas d'accord pendant un glisser
  (un bouton déjà enfoncé) ; désactivé en mode jeu ; `switch_lock` respecté ; LED qui clignote.
- Accord en cours oublié au débranchement de la souris.

```c
#define MOUSE_CHORD_SWITCH     1    // 0 = désactivé
#define MOUSE_CHORD_WINDOW_MS  100  // écart max entre les 2 appuis d'un accord
#define MOUSE_CHORD_DOUBLE_MS  700  // écart max entre la fin du 1er accord et le 2e
#define MOUSE_CHORD_MOVE_FLUSH 4    // mouvement qui libère tout de suite un appui retenu
```

| Fichier | Rôle |
|---|---|
| `src/chord.c`, `src/include/chord.h` | Machine à états pure `chord_process` / `chord_tick` |
| `tests/test_chord.c` | Tests (clic simple, maintien, glisser, autres boutons, accord seul, double, fenêtres, écarts mesurés) |
| `src/mouse.c` | `process_mouse_report` (avant le filtre « rien n'a changé »), `mouse_chord_task`, bascule |
| `src/main.c` | Tâche `mouse_chord_task` (cœur 1, comme le traitement souris) |
| `src/usb.c` | Remise à zéro au débranchement de la souris |
