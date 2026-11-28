---
id: capabilities
title: Déclarer des capacités
description: Définir les contrats réfléchis, les formes de flux, les versions et l'exposition.
section: Développement
order: 3
sourceRevision: 2
parent: integration
kind: guide
previous: integration
next: jobs
---

## Le contrat appartient à l'application {#contract}

Incluez `<cyeip/Capability.h>` ou les en-têtes du module choisi. Un type décrivant une capacité déclare `name`, `version`, `shape`, `Request` et `Result`. Les charges utiles sont des structures agrégées sérialisées par nom de champ avec reflect-cpp. Choisissez des noms stables propres à votre application, comme `myapp.add` ; les deux extrémités doivent réaliser des contrats compatibles.

`Runtime::declare<C>()` enregistre un contrat sans implémentation locale. `provide<C>()` le déclare et enregistre un gestionnaire. `start<C>()` déclare aussi le contrat avant le routage, ce qui convient à un client dépourvu d'implémentation locale.

## Choisir la forme du flux {#shapes}

| Forme | Requête et entrées supplémentaires | Résultats intermédiaires et final | Alias supplémentaires |
| --- | --- | --- | --- |
| `unary` | Une requête | Un résultat | Aucun |
| `serverStream` | Une requête | Fragments, puis résultat | `Chunk` |
| `clientStream` | Requête, puis entrées | Un résultat | `Input` |
| `bidiStream` | Requête, puis entrées | Fragments, puis résultat | `Input`, `Chunk` |

Déclarez `Input` et `Chunk` uniquement si la forme les exige. Le concept de capacité vérifie cette correspondance. `Emitter<C>::chunk()` et `Job<C>::onChunk()` existent pour les formes produisant des fragments ; `send()`, `closeInput()` et `nextInput()` pour celles consommant des entrées.

## Placement et exposition {#placement}

`Placement::any` est le défaut. `localOnly` interdit à la fois l'exécution distante et l'exposition par un hôte. `remoteOnly` retire le fournisseur local des choix de routage.

```cpp
static constexpr cyeip::Placement placement = cyeip::Placement::localOnly;
```

Passez `ProvideOptions{.expose = false}` pour garder une implémentation locale privée sans changer le placement du contrat. Un hôte expose les gestionnaires enregistrés admissibles ; `HostOptions::expose` ou `--expose` peuvent réduire cette liste. Une liste d'exposition vide signifie toutes les capacités admissibles, et non aucune.

## Versions et responsabilité de l'implémentation {#versions}

`Version` comporte un numéro majeur et mineur ; les versions majeures des capacités doivent correspondre. La négociation avec un pair vérifie aussi le protocole et l'identité applicative. Conservez le même `RuntimeOptions::appId` entre instances d'une application et changez le numéro majeur d'un contrat lors d'une modification incompatible.

Un gestionnaire retourne soit `C::Result`, soit `cyeip::Result<C::Result>`. `ProvideOptions::concurrency` limite les jobs simultanés d'une capacité ; zéro laisse le pool de workers imposer sa limite. Synchronisez l'accès à votre moteur si son implémentation ne supporte pas les accès concurrents.

Le drapeau optionnel `idempotent` est une métadonnée du contrat. Il ne garantit ni une exécution unique ni une politique automatique de nouvelle tentative. Le [routage et le repli](doc:routing#fallback) décrivent les véritables limites des tentatives.
