---
id: network
title: Connecter un hôte distant
description: Choisir une connexion directe, par tunnel, inversée ou par pont et l'authentifier.
section: Déploiement
order: 8
sourceRevision: 2
kind: guide
previous: engine-integration
next: services
---

## Choisir le sens de connexion {#modes}

Exécutez la même application et des contrats compatibles sur les deux machines. L'hôte expose les implémentations locales enregistrées ; le client choisit `peer:<name>`. CyEIP ne transfère pas de code exécutable et n'installe pas les moteurs de l'application sur l'hôte.

| Mode | Point d'écoute | À choisir lorsque |
| --- | --- | --- |
| Direct | Hôte | Le client peut joindre un port ouvert de l'hôte |
| Tunnel | Un tunnel externe rejoint la boucle locale de l'hôte | L'hôte ne peut pas recevoir directement de connexion entrante |
| Inversé | Client ; l'hôte initie la connexion | Le client possède une adresse d'écoute joignable |
| Pont | Processus `cyeip-relay` séparé | Aucune application ne peut recevoir de connexion entrante |

Ces commandes supposent `cyeip-demo` dans votre PATH. Les variables comme `HOST_FINGERPRINT` doivent contenir les valeurs réelles affichées par le point de connexion concerné.

## Première connexion sur la boucle locale {#loopback}

**Objectif :** vérifier l'exécution par un pair sur une machine avant de configurer TLS ou un point public. Prérequis : la [démonstration compilée](doc:quickstart#demo), accessible dans les deux terminaux.

Ouvrez deux terminaux. Dans le premier :

```sh
cyeip-demo --serve --listen 127.0.0.1:7777 --no-tls
```

L'hôte affiche un jeton généré. Dans le second, placez cette valeur dans `CYEIP_TOKEN`, puis lancez :

```sh
cyeip-demo --remote ws://127.0.0.1:7777 generate "bonjour" 12
```

Définissez une variable avec `$env:CYEIP_TOKEN = 'valeur'` dans PowerShell ou `export CYEIP_TOKEN='valeur'` dans un shell POSIX. Utilisez le véritable jeton, pas le mot `valeur`. Arrêtez l'hôte avec Ctrl+C.

**Résultat attendu :** le client reçoit les mots en flux et son résumé indique `peer:remote`. S'il indique `local`, vérifiez jeton, hôte actif, adresse et route avant de continuer. `--no-tls` sert ici uniquement à la boucle locale ; suivez les instructions TLS ci-dessous pour une autre machine.

## Connexion directe TLS {#direct}

Sur l'hôte :

```sh
cyeip-demo --serve --listen 0.0.0.0:7777
```

Autorisez le port choisi dans le pare-feu de votre déploiement. TLS est actif par défaut. Sur le client, définissez `CYEIP_TOKEN` et `HOST_FINGERPRINT` à partir de la sortie de l'hôte, puis :

```powershell
cyeip-demo --remote wss://host.example.com:7777 --fingerprint $env:HOST_FINGERPRINT generate "bonjour"
```

```sh
cyeip-demo --remote wss://host.example.com:7777 --fingerprint "$HOST_FINGERPRINT" generate "bonjour"
```

Remplacez le nom d'hôte illustratif. Les certificats auto-signés par défaut sont conservés dans un répertoire de configuration propre à l'utilisateur et à l'application, ce qui stabilise leurs empreintes. Fournissez `--tls-cert` et `--tls-key` pour votre propre certificat. Un certificat public reconnu utilise la vérification normale ; `--ca-file` ajoute un jeu d'autorités de confiance.

## Tunnel TLS {#tunnel}

Gardez l'hôte sur la boucle locale avec `--no-tls`, comme dans le premier exemple. Configurez votre tunnel pour rediriger son point d'accès HTTPS public vers `http://127.0.0.1:7777`, en prenant en charge les changements de protocole WebSocket. Passez cette adresse HTTPS au client avec `--remote`. CyEIP accepte les adresses HTTP/HTTPS et les convertit en transport WebSocket. Le jeton de l'hôte reste nécessaire.

Le tunnel est un logiciel distinct à installer et exploiter. CyEIP ne le crée pas et ne supprime pas les limites de session ou de ressources d'un fournisseur de notebooks. Dans un notebook, compilez la même application, puis exposez son hôte local. Conservez les jetons dans le mécanisme de secrets ou d'environnement du notebook.

## Connexion inversée {#reverse}

Sur la machine appelante, définissez `CYEIP_TOKEN` avec le jeton partagé avec l'hôte, puis démarrez :

```sh
cyeip-demo --wait-host 0.0.0.0:7777 generate "bonjour"
```

Ce client en attente présente un certificat TLS. Communiquez son empreinte affichée à l'hôte. Sur la machine distante, définissez le même `CYEIP_TOKEN` et `CLIENT_FINGERPRINT`, puis :

```sh
cyeip-demo --serve --no-listen --connect-to wss://client.example.com:7777 --fingerprint "$CLIENT_FINGERPRINT"
```

Dans PowerShell, utilisez `$env:CLIENT_FINGERPRINT`. L'empreinte à épingler appartient au client en attente. Son certificat par défaut persiste entre les lancements. Un nouveau job attend jusqu'à `PeerOptions::connectWaitMs` (10 secondes par défaut) pendant une connexion en cours. Si la préparation dure plus longtemps et provoque un repli local, relancez le client lorsque l'hôte essaie de se connecter, ou augmentez ce délai avec les options C++ ou le JSON du pair.

## Pont {#relay}

Lancez `cyeip-relay` sur une machine joignable par les deux applications. TLS est actif par défaut. Placez la clé privée d'enregistrement et les empreintes dans votre environnement. Dans un shell POSIX :

```sh
cyeip-relay --listen 0.0.0.0:8443 --key "$RELAY_KEY"
cyeip-demo --serve --no-listen --relay wss://relay.example.com:8443 --relay-key "$RELAY_KEY" --fingerprint "$RELAY_FINGERPRINT"
```

Il s'agit de processus distincts restant actifs. Dans PowerShell, utilisez `$env:RELAY_KEY` et `$env:RELAY_FINGERPRINT`. Communiquez au client la salle et le jeton affichés par l'hôte, puis lancez :

```sh
cyeip-demo --relay wss://relay.example.com:8443 --room "$ROOM" --fingerprint "$RELAY_FINGERPRINT" generate "bonjour"
```

Le jeton de l'hôte vient de `CYEIP_TOKEN` ; la clé d'enregistrement du pont est distincte et sert aux hôtes créant des salles. Les sessions sont chiffrées de bout en bout par défaut avec X25519 et AES-256-GCM, et des clés liées au jeton. Le pont observe toujours les métadonnées de connexion, les volumes et les horaires du trafic. TLS protège chaque connexion au pont. Avec un certificat public reconnu, l'option d'empreinte du pont est inutile.

## Exposition et déconnexions {#security}

Utilisez `--expose demo.generate,demo.wordcount` pour restreindre les capacités annoncées. Les gestionnaires `localOnly` ne sont jamais exposés. Par défaut, l'hôte admet 8 clients, 16 jobs par client et conserve les sessions déconnectées 60 secondes pour permettre reconnexion et rejeu. Les limites de ressources et de cache se règlent dans `HostOptions`.

La reprise dépend de ce délai et du maintien de l'hôte en fonctionnement ; elle ne constitue pas une persistance durable des jobs. Après expiration, examinez l'erreur du job pour décider d'une nouvelle tentative. Évitez `--insecure` hors d'un déploiement contrôlé : cette option autorise une écoute en clair au-delà de la boucle locale.
