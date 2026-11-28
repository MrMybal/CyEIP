---
id: overview
title: Découvrir CyEIP
description: Choisir où exécuter les capacités d'une application sans changer son code d'appel.
section: Démarrer
order: 0
sourceRevision: 3
kind: guide
previous:
next: quickstart
---

## Une application, plusieurs moteurs {#purpose}

CyEIP (Cy External Interface Protocol) est une bibliothèque C++20 sous licence MIT. Une application déclare des capacités typées et peut les exécuter dans son propre processus, dans une autre instance de la même application ou via un adaptateur de service. Le code appelant conserve les mêmes interfaces `Runtime::start<C>()` et `Job<C>`.

Le moteur local reste le choix par défaut. Un pair est votre application lancée en mode hôte ; ce n'est pas un serveur acceptant du code arbitraire. Un service externe réalise un contrat connu grâce à un adaptateur. L'adaptateur OpenAI optionnel prend en charge le contrat `llm.chat` de `Std`.

```diagram
{"type":"flow","title":"Choisir un fournisseur d'exécution","nodes":[{"id":"app","label":"Application / Job<C>","x":0,"y":140,"width":230},{"id":"route","label":"Routage du Runtime","x":270,"y":140,"width":230},{"id":"local","label":"Moteur local","x":550,"y":0,"width":230},{"id":"peer","label":"Même application : hôte","x":550,"y":140,"width":230},{"id":"service","label":"Adaptateur de service","x":550,"y":280,"width":230}],"edges":[{"from":"app","to":"route"},{"from":"route","to":"local"},{"from":"route","to":"peer"},{"from":"route","to":"service"}],"description":"L'appelant démarre un job typé. Le routage choisit le moteur qui l'exécute."}
```

## Choisir votre point de départ {#start}

| Objectif | Lecture |
| --- | --- |
| Compiler CyEIP et essayer la démonstration | [Démarrage rapide](doc:quickstart) |
| Ajouter la bibliothèque à une application CMake | [Intégration](doc:integration) |
| Adapter un moteur IA ou de calcul lourd existant | [Guide d'implémentation des moteurs](doc:engine-integration) |
| Définir vos propres contrats | [Capacités](doc:capabilities) |
| Traiter un flux sans bloquer l'interface | [Jobs et événements](doc:jobs) |
| Choisir les moteurs et les replis | [Routage](doc:routing) |
| Exécuter la même application sur une autre machine | [Modes réseau](doc:network) |
| Connecter un service de discussion compatible OpenAI | [Services](doc:services) |

Suivez le parcours principal avec **Suivant** : compiler la démonstration, intégrer une capacité, puis la déployer. Les liens par objectif ci-dessus permettent d'aller directement vers un moteur existant ou un problème de connexion.

## Rôle des modules {#modules}

| Cible CMake | Rôle | Dépendances CyEIP |
| --- | --- | --- |
| `CyEIP::Core` | Capacités, runtime, jobs, ressources, configuration | Aucune |
| `CyEIP::Std` | Contrats partagés optionnels, actuellement `llm.chat` | Core |
| `CyEIP::Net` | Protocole, WebSockets, TLS, pont et chiffrement | Core |
| `CyEIP::Peer` | Fournisseur distant du côté appelant | Net |
| `CyEIP::Host` | Exposition des implémentations locales enregistrées | Net |
| `CyEIP::OpenAI` | Adaptateur de discussion compatible OpenAI | Std, Net |
| `CyEIP::Cli` | Options communes, messages de connexion, boucle hôte | Peer, Host |
| `CyEIP::CyEIP` | Tous les modules activés et leurs macros de disponibilité | Modules activés |

Core ne contient aucune capacité propre à une application. CyEIP ne fournit pas d'interface graphique et n'impose ni bibliothèque d'interface, ni environnement GPU, ni modèle. Ce travail appartient à vos gestionnaires.

Les flèches vont d'un module vers ses dépendances. Sélectionnez un nœud pour son rôle et son lien. **Explorer le graphe** active déplacement/zoom ; **Vue texte : nœuds et connexions** présente les mêmes relations en liste. La cible globale regroupe les modules activés.

```graph
{"id":"module-map","title":"Dépendances des modules","controls":"minimal","nodes":[{"id":"core","title":"Core","description":"Jobs typés, ressources et routage.","x":0,"y":140,"inputs":[{"id":"used","label":"Utilisé par","type":"data"}],"outputs":[{"id":"needs","label":"Dépend de","type":"data"}],"link":"doc:api#runtime"},{"id":"std","title":"Std","description":"Contrats partagés optionnels, dont llm.chat.","x":320,"y":0,"inputs":[{"id":"used","label":"Utilisé par","type":"data"}],"outputs":[{"id":"needs","label":"Dépend de","type":"data"}],"link":"doc:capabilities"},{"id":"net","title":"Net","description":"Transport, TLS et protocole.","x":320,"y":280,"inputs":[{"id":"used","label":"Utilisé par","type":"data"}],"outputs":[{"id":"needs","label":"Dépend de","type":"data"}],"link":"doc:network"},{"id":"peer","title":"Peer","description":"Exécuter sur une autre instance de l'application.","x":640,"y":140,"inputs":[{"id":"used","label":"Utilisé par","type":"data"}],"outputs":[{"id":"needs","label":"Dépend de","type":"data"}],"link":"doc:network"},{"id":"host","title":"Host","description":"Exposer les gestionnaires locaux enregistrés.","x":640,"y":420,"inputs":[{"id":"used","label":"Utilisé par","type":"data"}],"outputs":[{"id":"needs","label":"Dépend de","type":"data"}],"link":"doc:network"},{"id":"openai","title":"OpenAI","description":"Joindre une API de discussion compatible existante.","x":640,"y":0,"inputs":[{"id":"used","label":"Utilisé par","type":"data"}],"outputs":[{"id":"needs","label":"Dépend de","type":"data"}],"link":"doc:services"},{"id":"cli","title":"Cli","description":"Configurer clients et hôtes par les options de commande.","x":960,"y":280,"inputs":[{"id":"used","label":"Utilisé par","type":"data"}],"outputs":[{"id":"needs","label":"Dépend de","type":"data"}],"link":"doc:cli"}],"links":[{"from":["std","needs"],"to":["core","used"]},{"from":["net","needs"],"to":["core","used"]},{"from":["peer","needs"],"to":["net","used"]},{"from":["host","needs"],"to":["net","used"]},{"from":["openai","needs"],"to":["std","used"]},{"from":["openai","needs"],"to":["net","used"]},{"from":["cli","needs"],"to":["peer","used"]},{"from":["cli","needs"],"to":["host","used"]}]}
```

## Version et périmètre {#scope}

Ce manuel décrit CyEIP 0.1.0, en développement. Windows et Linux sont les cibles de compilation établies dans le projet ; un preset macOS existe, mais macOS reste non vérifié. Les contrats, la sérialisation et les paramètres de déploiement appartiennent à votre application. Consultez les [limites et le dépannage](doc:troubleshooting#limits) et la [licence MIT](doc:license).
