---
id: services
title: Connecter un service de discussion
description: Router le contrat optionnel llm.chat vers une API compatible OpenAI.
section: Déploiement
order: 9
sourceRevision: 2
parent: network
kind: guide
previous: network
next: cli
---

## Activer l'adaptateur {#adapter}

Compilez `OpenAI` ; ce module entraîne `Std`, `Net` et `Core`. Le fournisseur réalise `cyeip::llm::Chat`, une capacité `serverStream` nommée `llm.chat`. Cet adaptateur appelle une API HTTP externe ; il n'utilise pas le protocole de pair CyEIP.

```cpp
cyeip::adapters::openai::Options options;
options.baseUrl = "http://localhost:11434/v1";
options.model = "llama3.2";
cyeip::adapters::openai::addService(runtime, "chat", options);
runtime.setRoute("llm.chat", {"service:chat", {}});
cyeip::llm::ChatRequest request;
request.messages = {{"user", "Présente brièvement ce projet."}};
auto job = runtime.start<cyeip::llm::Chat>(request);
job.onChunk([](const cyeip::llm::ChatChunk& chunk) {
    std::fputs(chunk.text.c_str(), stdout);
});
auto result = job.wait();
```

Le fragment suppose un runtime et les en-têtes appropriés. Vérifiez `result` avant de l'utiliser. Un service doit déjà fonctionner et proposer le modèle demandé.

## Essayer la démonstration {#demo}

Avec un point d'accès local compatible OpenAI configuré séparément :

```sh
cyeip-demo chat "Explique CyEIP" --service http://localhost:11434/v1 --model llama3.2
```

Pour un point d'accès HTTPS authentifié, fournissez sa clé dans une variable d'environnement :

```sh
cyeip-demo chat "Bonjour" --service https://api.openai.com/v1 --model "$CHAT_MODEL" --api-key-env OPENAI_API_KEY
```

Dans PowerShell, utilisez `$env:CHAT_MODEL`. Donnez à `CHAT_MODEL` le nom d'un modèle proposé par votre service et gardez `OPENAI_API_KEY` hors du dépôt. CyEIP ne choisit ni ne télécharge le modèle. Sa disponibilité dépend du fournisseur et des paramètres de votre compte.

## Requête et résultats {#contract}

`ChatRequest::messages` contient des couples rôle/contenu. `params` contient model, temperature, topP, maxTokens et les chaînes d'arrêt. Un modèle vide dans la requête utilise celui de l'adaptateur ; zéro maxTokens laisse le défaut du fournisseur. `extra` contient les options propres au fournisseur sous forme de valeurs JSON textuelles ou de chaînes simples.

`ChatChunk::text` fournit le contenu incrémental. `ChatResult` contient le texte complet, le motif d'arrêt, le modèle et l'utilisation des tokens. Vérifiez les valeurs retournées plutôt que de supposer que tous les services compatibles fournissent les mêmes champs de comptage.

## Paramètres de connexion {#options}

`Options` fournit `baseUrl`, `apiKey`, `model`, les `headers` HTTP supplémentaires, `timeoutMs` (120000 par défaut), `caFile` et `insecureSkipVerify`. Conservez la vérification TLS normale en HTTPS. Réservez `insecureSkipVerify` aux essais contrôlés. Pour le chargement JSON, installez la fabrique d'adaptateur avant `configureFromFile()` et utilisez `apiKey: "env:OPENAI_API_KEY"`.

L'adaptateur couvre le contrat de discussion textuelle déclaré. Il ne fournit ni moteur de modèles, ni client API généraliste, ni conversion arbitraire d'une capacité vers un service.
