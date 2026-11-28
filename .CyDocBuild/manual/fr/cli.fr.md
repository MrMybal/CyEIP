---
id: cli
title: Référence de la ligne de commande
description: Options communes du client et de l'hôte, commandes de démonstration et pont.
section: Déploiement
order: 10
sourceRevision: 2
parent: network
kind: guide
previous: services
next: api
---

## Options communes de l'application {#shared}

Les applications utilisant `cyeip::cli::parse()` récupèrent les arguments inconnus pour leurs propres commandes. `--help-cyeip` demande l'aide commune. La démonstration accepte aussi `--help` et `-h`.

| Option | Rôle |
| --- | --- |
| `--cyeip-config file` | Charger les pairs, services et routes JSON avec les fabriques installées |
| `--token token` | Jeton d'accès de l'hôte ; sinon utiliser `CYEIP_TOKEN` |
| `--fingerprint sha256:...` | Épingler selon le mode le certificat de l'hôte, du client en attente ou du pont |
| `--ca-file pem` | Autorités de certification supplémentaires |
| `--verbose` | Afficher les transitions de connexion intermédiaires |

## Client {#client}

Choisissez exactement un mode de connexion lorsque vous configurez un pair par les options.

| Option | Rôle |
| --- | --- |
| `--remote url` | Joindre directement un hôte ou un tunnel |
| `--relay url --room id` | Rejoindre la salle de l'hôte sur un pont |
| `--wait-host address` | Attendre une connexion inversée |
| `--peer-name name` | Suffixe du fournisseur ; défaut `remote` |

Ces options créent une route vers le pair avec repli local. `--remote` et `--wait-host` ne peuvent pas accompagner `--serve`.

## Hôte {#host}

| Option | Rôle |
| --- | --- |
| `--serve` | Exécuter l'hôte jusqu'à interruption |
| `--listen address` | Écouter ; défaut `127.0.0.1:7777` |
| `--no-listen` | Désactiver l'écoute lors d'une connexion à un client ou un pont |
| `--connect-to url` | Joindre un client en attente inversée |
| `--relay url` | Enregistrer une salle sur un pont |
| `--room id` | Choisir une salle ; sinon en générer une |
| `--relay-key key` | Clé d'enregistrement exigée par le pont |
| `--no-tls` | Désactiver TLS à l'écoute, normalement sur la boucle locale derrière un tunnel |
| `--insecure` | Autoriser une écoute en clair hors de la boucle locale |
| `--tls-cert pem --tls-key pem` | Utiliser un certificat et sa clé privée |
| `--cert-dir directory` | Stocker ici le certificat auto-signé généré |
| `--expose a,b` | Restreindre les noms de capacités admissibles |
| `--machine key=value` | Ajouter des métadonnées de machine annoncées ; répétable |

Les options de certificat TLS configurent aussi le certificat d'un client en attente. Les API C++ proposent d'autres délais et quotas, sans option CLI individuelle.

## Commandes de démonstration {#demo}

| Commande | Comportement |
| --- | --- |
| `generate prompt [words]` | Émettre des mots déterministes ; défaut 12, plage 1–100000 |
| `wordcount file` | Compter les mots et caractères de fin de ligne, retourner un rapport |
| `where` | Retourner la description de la machine locale ; jamais à distance |
| `status` | Afficher routes et fournisseurs après un bref délai de connexion |
| `chat message --service url --model name [--api-key-env VAR]` | Appeler un service de discussion textuelle configuré |

`wordcount` compte les caractères de fin de ligne sans ajouter implicitement une dernière ligne à un fichier dépourvu de terminaison. Les sorties peuvent contenir des informations de machine ; relisez-les avant de les partager.

## Exécutable du pont {#relay}

`cyeip-relay` accepte `--listen` (défaut `0.0.0.0:8443`), `--key`, `--tls-cert`, `--tls-key`, `--cert-dir` (défaut `./cyeip-relay-tls`), `--no-tls`, `--max-rooms` (256), `--max-sessions` (16 par salle), `--version` et `--help`. Cet exécutable possède son propre analyseur ; `CYEIP_TOKEN` n'est pas sa clé d'enregistrement.
