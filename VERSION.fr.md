# CyEIP 0.1.0

[English](VERSION.md) · [Français](VERSION.fr.md)

**Statut : en développement.** Il s'agit de la version des sources déclarée par CMake et le manifeste vcpkg. Aucune date de publication ni téléchargement binaire n'est attribué ici.

## Fonctions disponibles

- Capacités typées propres à l'application, gestionnaires locaux sur workers et routage configurable des fournisseurs.
- Jobs unitaires et en flux, progression, annulation coopérative et événements sur le thread applicatif.
- Modes pair et hôte avec TLS, épinglage de certificat, jetons, transfert de ressources et reprise de session bornée.
- Déploiement direct, inversé, compatible avec un tunnel et via un pont ; chiffrement de bout en bout des sessions relayées.
- Contrat optionnel `llm.chat` et adaptateur compatible OpenAI.
- Sélection des modules CMake, exports d'installation, exemples, cibles de fuzzing et scripts de vérification locaux.

## Changements présents dans cette version source

- Définitions Boost.Asio/Beast cohérentes entre consommateurs réseau et corrections de compilation Linux.
- Corrections de l'arrêt réseau et de la durée de vie du thread d'entrées-sorties.
- Certificats persistants du client inversé, publication immédiate des états de connexion et intervalle de nouvelle tentative réduit pour l'hôte inversé.
- Signalement des sessions fermées avant authentification et meilleure gestion des erreurs de la démonstration.

## Limites connues

- macOS reste non vérifié malgré le preset fourni. Windows et Linux sont les cibles de compilation établies dans le projet.
- Les contrats publics et l'implémentation évoluent encore. Examinez la compatibilité avant de mettre une application à jour.
- Le rejeu des sessions est borné par le délai de conservation de l'hôte et ne persiste pas après son redémarrage.
- Le générateur de démonstration est synthétique. Moteurs réels, modèles, tunnels et comptes de services sont fournis séparément.
- L'adaptateur de service couvre la discussion textuelle, pas toutes les fonctions de chaque API compatible.

Aucun suivi de problèmes hébergé ni publication binaire n'est lié dans ce dépôt local. Cette liste ne signifie pas que le logiciel ne comporte aucun autre défaut. Consultez le [manuel](Documentation/Documentation.html#/fr/troubleshooting) pour le diagnostic et la [licence MIT](LICENSE) pour les conditions.
