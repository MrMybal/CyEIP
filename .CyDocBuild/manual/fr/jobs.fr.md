---
id: jobs
title: Jobs, flux et événements
description: Recevoir les événements sur le thread applicatif, annuler un travail et envoyer des entrées.
section: Développement
order: 4
sourceRevision: 2
parent: capabilities
kind: guide
previous: capabilities
next: resources
---

## Faire avancer la file d'événements {#events}

`Runtime::start<C>(request)` retourne un `Job<C>` copiable. Les opérations réseau s'exécutent sur le thread d'entrées-sorties réseau ; les gestionnaires locaux sur un pool de workers. Les callbacks applicatifs et les changements d'état livrés sont mis en attente. Appelez `runtime.poll()` depuis chaque frame ou votre boucle d'événements, ou fournissez avec `setDispatcher()` une fonction qui poste les closures dans cette boucle.

Dans une application en ligne de commande, `job.wait()` dépile les événements sur le thread appelant jusqu'à la fin du job. Il peut donc exécuter des callbacks applicatifs. `pollFor(duration)` attend puis dépile les événements, ce qui convient à une boucle CLI personnalisée. Ne bloquez jamais le thread réseau et n'utilisez pas un long `wait()` dans une frame d'interface.

```cpp
auto job = runtime.start<MyStream>(request);
job.onChunk([](const MyStream::Chunk& chunk) { showText(chunk.text); });
job.onProgress([](const cyeip::Progress& p) { updateProgress(p.fraction); });
// À chaque frame applicative :
runtime.poll();
if (job.finished()) {
    auto outcome = job.result();
    if (outcome && *outcome) { /* utiliser outcome->value() */ }
}
```

`MyStream`, `showText` et `updateProgress` représentent votre contrat et vos fonctions d'interface. L'[exemple d'intégration](doc:integration#example) est un programme complet compilable.

```diagram
{"type":"sequence","title":"Livrer un job en flux","description":"Les workers produisent les événements ; la boucle applicative livre les callbacks.","actors":[{"id":"app","label":"Application / interface"},{"id":"runtime","label":"Runtime"},{"id":"worker","label":"Moteur local"}],"messages":[{"from":"app","to":"runtime","label":"start<C>()"},{"from":"runtime","to":"worker","label":"Gestionnaire provide<C>()"},{"from":"worker","to":"runtime","label":"chunk / progress","reply":true},{"from":"app","to":"runtime","label":"poll()"},{"from":"runtime","to":"app","label":"onChunk / onProgress","reply":true},{"from":"worker","to":"runtime","label":"Result<T>","reply":true},{"from":"app","to":"runtime","label":"poll()"},{"from":"runtime","to":"app","label":"onDone","reply":true}]}
```

## Lire le résultat et l'état {#results}

Les états sont `pending`, `preparing`, `running`, `completed`, `failed` et `cancelled`. `result()` ne contient aucune valeur avant la fin, puis contient un `Result<C::Result>` optionnel. Vérifiez les deux niveaux. `error()` expose une erreur normalisée optionnelle ; `provider()` indique le fournisseur choisi.

`onDone()` reçoit l'issue du job. `onProgress()` reçoit une fraction, une étape et un message ; une fraction négative signifie que la progression est inconnue. Pour les flux de fragments, `takeChunks()` récupère ceux livrés par le dépilage lorsqu'aucun callback de fragments n'était installé.

`wait(timeout)` retourne une erreur `timeout` si l'attente expire ; il ne demande pas l'annulation. Conservez le job pour observer sa fin ultérieure, ou appelez explicitement `cancel()`.

## Coopérer avec l'annulation {#cancel}

L'appelant utilise `job.cancel()`. Un gestionnaire local doit consulter régulièrement `out.cancelled()` et libérer rapidement les ressources applicatives. L'annulation ne peut pas interrompre de force une fonction arbitraire du moteur. `StartOptions::cancelOnDrop` vaut false par défaut ; activez-le pour demander l'annulation à la destruction de la dernière garde de handle associée.

## Envoyer des entrées de flux {#inputs}

Pour `clientStream` et `bidiStream`, appelez `job.send(input)` et vérifiez le booléen retourné. Appelez `closeInput()` après la dernière entrée. Le gestionnaire consomme les entrées avec `out.nextInput()`, qui bloque un worker jusqu'à une entrée, une fermeture ou une annulation. Un optionnel vide termine cette boucle. Les fragments et la progression utilisent `out.chunk()` et `out.progress()`.
