---
id: routing
title: Routage et configuration JSON
description: Choisir les fournisseurs, définir les replis et lire les secrets dans l'environnement.
section: Développement
order: 6
sourceRevision: 2
parent: integration
kind: guide
previous: resources
next: engine-integration
---

## Choisir un fournisseur {#selection}

Les identifiants de fournisseurs sont `local`, `peer:<name>` et `service:<name>`. `setRoute(name, route)` affecte une route à une capacité ou un groupe ; `setDefaultRoute(route)` couvre les autres capacités. La route d'une capacité prime sur celle de son groupe configuré, qui prime sur le défaut.

```cpp
runtime.setRoute("myapp.add", {"peer:workstation", {"local"}});
auto job = runtime.start<Add>({20, 22});
auto local = runtime.start<Add>({20, 22}, {.provider = "local"});
```

Un `StartOptions::provider` explicite contourne les routes configurées et leurs replis ; les restrictions de placement restent appliquées. `resolve(name)` retourne le fournisseur actuellement utilisable, ou une chaîne vide. Cette sélection ponctuelle ne promet pas que la connexion réseau restera disponible.

## Configurer depuis un fichier {#json}

Installez les fabriques de fournisseurs avant de charger leurs sections : `peer::install(runtime)` pour les pairs, `adapters::openai::install(runtime)` pour les services, ou `installAll(runtime)` avec la cible globale. Vérifiez le `Result<void>` retourné par `configureFromFile()`.

```json
{
  "cyeip": 1,
  "peers": {
    "workstation": {
      "url": "wss://host.example.com:7777",
      "token": "env:CYEIP_TOKEN"
    }
  },
  "services": {
    "chat": {
      "adapter": "openai",
      "baseUrl": "http://localhost:11434/v1",
      "model": "llama3.2"
    }
  },
  "capabilities": {
    "myapp.add": { "provider": "peer:workstation", "fallback": ["local"] },
    "llm.chat": { "provider": "service:chat", "fallback": [] }
  },
  "default": { "provider": "local", "fallback": [] }
}
```

Utilisez votre véritable hôte et une autorité de confiance ou un certificat épinglé. `host.example.com` est illustratif. Ajoutez un champ `fingerprint` pour un hôte auto-signé. Nommez le fichier `cyeip.local.json` s'il contient des paramètres locaux ; le dépôt ignore ce nom. Fournissez les identifiants par références à l'environnement au lieu d'enregistrer leurs valeurs dans Git.

L'objet `groups` associe des noms de groupes à des listes de capacités. Routez un groupe en plaçant son nom dans `capabilities`. `Config::parse()`, `load()` et `toJson()` permettent à l'application de gérer sa propre configuration. Charger une configuration remplace les tables de routes et de groupes du runtime.

## Comprendre le déclenchement du repli {#fallback}

Le routage essaie les candidats dans l'ordre, en sautant les fournisseurs absents ou incompatibles. Avant l'émission de progression ou de fragments, ces erreurs permettent d'essayer le candidat suivant : `unavailable`, `notFound`, `versionMismatch`, `unauthenticated`, `permissionDenied`, `resourceExhausted`, `connectionLost`.

Après émission de progression ou de fragments, une erreur termine le job au lieu de le relancer silencieusement ailleurs. `providerError`, `invalidArgument`, `timeout`, `cancelled` et `internal` ne provoquent pas de repli. Concevez les effets de bord avec soin : l'absence d'événement émis ne prouve pas que le moteur n'a effectué aucun travail.

Les options CLI de pair installent une route par défaut vers le pair avec repli local. Pour imposer un échec si l'hôte est indisponible, configurez une route sans repli dans votre application ou le fichier JSON.

## Résoudre les identifiants {#secrets}

Le résolveur par défaut lit `env:VARIABLE` ; une variable absente ne fournit aucune valeur. Les chaînes littérales sont transmises telles quelles. Un `RuntimeOptions::secretResolver` personnalisé peut consulter le gestionnaire d'identifiants de votre application. Le fichier JSON n'est pas un coffre-fort chiffré.
