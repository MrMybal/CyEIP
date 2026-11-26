---
id: troubleshooting
title: Dépannage et limites
description: Diagnostiquer les problèmes de connexion, routage, callbacks et compilation.
section: Déploiement
parent: network
order: 23
sourceRevision: 1
---

## Commencer par le fournisseur {#diagnosis}

Lancez `cyeip-demo status` avec les mêmes options de pair/configuration, ou consultez `Runtime::resolve()`, `status()`, `providers()` et les événements de connexion. Ajoutez `--verbose` pour les transitions intermédiaires. Une commande réussie peut avoir utilisé le repli local ; vérifiez son fournisseur avant de conclure que l'hôte distant a travaillé.

| Symptôme | Vérification |
| --- | --- |
| Le job s'exécute localement | Pair indisponible, contrat non exposé ou connexion dépassant `connectWaitMs` ; vérifier le repli |
| `unauthenticated` | Jetons différents ou variable d'environnement absente |
| Échec de vérification TLS | Épingler le certificat du point joint ; client en attente en mode inversé, pont en mode pont |
| `permissionDenied` | Identité applicative différente ou capacité non exposée |
| `versionMismatch` | Versions du protocole ou versions majeures des capacités différentes |
| `resourceExhausted` | Limites clients/jobs/trames/ressources/cache, disque et mémoire disponibles |
| L'interface ne reçoit pas de callbacks | Appeler `poll()` dans la boucle applicative ou installer un dispatcher |
| `wait` retourne `timeout` mais le travail continue | Une attente bornée n'annule pas ; appeler `cancel()` si nécessaire |
| Pair/service JSON introuvable | Installer la fabrique de fournisseur appropriée avant le chargement |

## Problèmes de compilation {#build}

Utilisez `tools/check.ps1` sous Windows pour charger l'environnement Visual Studio et son vcpkg. Gardez des jeux d'outils MSVC compatibles entre dépendances et application. Sous Linux, réduisez le parallélisme avec `tools/check.sh -j 1` si la mémoire manque. Si votre code inclut Boost à côté d'implémentations CyEIP, harmonisez les définitions Asio/Beast ; leur mélange peut violer la règle de définition unique.

Avec un paquet installé, conservez la chaîne vcpkg et faites pointer `CMAKE_PREFIX_PATH` sur le préfixe d'installation. Les dépendances de modules s'ajoutent automatiquement, mais désactiver un module retire son implémentation et sa cible de cette compilation.

## Limites opérationnelles {#limits}

CyEIP 0.1.0 est en développement. macOS possède un preset, mais reste non vérifié. Modèles, moteurs, pilotes GPU, environnements notebook, ponts publics et tunnels relèvent du déploiement, pas de la bibliothèque.

Reconnexion et rejeu sont bornés par le délai de conservation des sessions, 60 secondes par défaut. Redémarrer l'hôte ne restaure pas les jobs depuis un stockage durable. Le repli ne garantit pas une transaction exécutée une seule fois. L'annulation des gestionnaires applicatifs est coopérative.

L'adaptateur compatible OpenAI traite le contrat optionnel de discussion textuelle, pas toutes les fonctions propres à chaque API. Les quotas de ressources ne réservent pas de capacité machine. Un cache ou répertoire temporaire de job n'est pas un stockage permanent.

## Signaler un problème reproductible {#report}

Précisez version CyEIP, plateforme/compilateur, modules activés, mode de connexion et un contrat/configuration minimal reproduisant le problème. Retirez jetons, clés privées, chemins personnels et informations identifiant une machine des éléments partagés. Les instructions de développement du dépôt décrivent les vérifications locales ; aucune CI hébergée n'est nécessaire.
