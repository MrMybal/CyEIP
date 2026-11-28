---
id: troubleshooting
title: Dépannage et limites
description: Diagnostiquer les problèmes de connexion, routage, callbacks et compilation.
section: Référence
order: 12
sourceRevision: 2
kind: guide
previous: api
next: license
---

## Commencer par le fournisseur {#diagnosis}

Lancez `cyeip-demo status` avec les mêmes options de pair/configuration, ou consultez `Runtime::resolve()`, `status()`, `providers()` et les événements de connexion. Ajoutez `--verbose` pour les transitions intermédiaires. Une commande réussie peut avoir utilisé le repli local ; vérifiez son fournisseur avant de conclure que l'hôte distant a travaillé.

| Symptôme | Vérification et solution | Signe de réussite |
| --- | --- | --- |
| Le job reste local | Vérifiez hôte actif, adresse/jeton et contrat exposé. Examinez le repli ; [imposez un fournisseur](doc:routing#selection) pour un contrôle strict. | `job.provider()` ou le résumé CLI indique le pair voulu. |
| `unauthenticated` | Définissez le même jeton d'hôte des deux côtés et vérifiez la résolution des variables d'environnement. | La connexion est prête et le job tourne sur le pair. |
| Échec de vérification TLS | Épinglez le certificat du point joint : hôte en mode direct, client en attente en mode inversé, pont en mode pont. Comparez son empreinte à sa sortie. | TLS se connecte sans désactiver la vérification. |
| `permissionDenied` | Faites correspondre `appId` et exposez la capacité sur l'hôte ; gardez les opérations locales en local. | Le contrat distant prévu est disponible. |
| `versionMismatch` | Déployez des versions compatibles du protocole et des versions majeures des capacités. | Le pair accepte le contrat. |
| `resourceExhausted` | Identifiez la limite clients/jobs/trames/ressources/cache et le disque/la mémoire disponibles. Réduisez la charge ou adaptez la [limite hôte](doc:resources#limits). | Une charge respectant le budget configuré aboutit. |
| Aucun callback dans l'interface | Appelez `poll()` sur le thread applicatif ou postez les événements via son dispatcher. Consultez les [événements](doc:jobs#events). | Les callbacks de fragments, progression et fin mettent l'interface à jour. |
| `wait` retourne `timeout` mais le travail continue | Appelez `cancel()` si vous voulez arrêter ; le moteur doit consulter l'annulation. | Le gestionnaire s'arrête et le job se termine ; une attente bornée seule ne l'arrête pas. |
| Pair/service JSON introuvable | Installez la fabrique correspondante avant la configuration et vérifiez l'erreur retournée. | Le fournisseur apparaît dans `providers()` et peut être choisi. |
| Le cache des modèles ou les résultats disparaissent | Réservez à `workDirectory` un dossier dédié jetable ; stockez poids et résultats conservés ailleurs. Consultez les [fichiers moteur](doc:engine-integration#resources). | La fermeture du runtime préserve les fichiers stockés séparément. |

## Problèmes de compilation {#build}

Commencez par la première erreur du compilateur/de configuration plutôt que la dernière cible en échec. **Résultat attendu :** le script local termine et le programme consommant le paquet par `find_package` s'exécute.

Utilisez `tools/check.ps1` sous Windows pour charger l'environnement Visual Studio et son vcpkg. Gardez des jeux d'outils MSVC compatibles entre dépendances et application. Sous Linux, réduisez le parallélisme avec `tools/check.sh -j 1` si la mémoire manque. Si votre code inclut Boost à côté d'implémentations CyEIP, harmonisez les définitions Asio/Beast ; leur mélange peut violer la règle de définition unique.

Avec un paquet installé, conservez la chaîne vcpkg et faites pointer `CMAKE_PREFIX_PATH` sur le préfixe d'installation. Les dépendances de modules s'ajoutent automatiquement, mais désactiver un module retire son implémentation et sa cible de cette compilation.

## Limites opérationnelles {#limits}

CyEIP 0.1.0 est en développement. macOS possède un preset, mais reste non vérifié. Modèles, moteurs, pilotes GPU, environnements notebook, ponts publics et tunnels relèvent du déploiement, pas de la bibliothèque.

Reconnexion et rejeu sont bornés par le délai de conservation des sessions, 60 secondes par défaut. Redémarrer l'hôte ne restaure pas les jobs depuis un stockage durable. Le repli ne garantit pas une transaction exécutée une seule fois. L'annulation des gestionnaires applicatifs est coopérative.

L'adaptateur compatible OpenAI traite le contrat optionnel de discussion textuelle, pas toutes les fonctions propres à chaque API. Les quotas de ressources ne réservent pas de capacité machine. Un cache ou répertoire temporaire de job n'est pas un stockage permanent.

## Signaler un problème reproductible {#report}

Précisez version CyEIP, plateforme/compilateur, modules activés, mode de connexion et un contrat/configuration minimal reproduisant le problème. Retirez jetons, clés privées, chemins personnels et informations identifiant une machine des éléments partagés. Les instructions de développement du dépôt décrivent les vérifications locales ; aucune CI hébergée n'est nécessaire.
