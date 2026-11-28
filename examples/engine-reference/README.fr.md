# Référence d'intégration IA et calcul

[English](README.md) · [Français](README.fr.md)

Cette application sous licence MIT illustre la séparation du guide entre moteur existant, gestionnaires CyEIP typés et code appelant. Consultez le [guide d'implémentation complet](../../Documentation/Documentation.html#/fr/engine-integration).

- `TextEngine` est un moteur d'écho explicitement nommé `demo-text`. Remplacez-le et sa traduction dans le gestionnaire par votre SDK ; ce n'est pas un modèle IA.
- `NumericEngine` lit des nombres finis séparés par des espaces, les multiplie par un gain, écrit les échantillons transformés et retourne leur valeur efficace (RMS).
- Les gestionnaires partagent un mutex de périphérique et limitent chacun leur concurrence à 1. Cette sérialisation illustrative ne remplace pas le thread/ordonnanceur requis par un SDK avec affinité de thread.
- Le même exécutable fonctionne en local ou en pair/hôte. La configuration de service optionnelle route `llm.chat` vers un serveur de modèles existant.

Compilez avec Cli et OpenAI activés. Depuis la racine du dépôt :

```powershell
.\tools\check.ps1
$engine = (Resolve-Path '.\build\windows-clang\examples\Debug\cyeip-engine-reference.exe').Path
& $engine chat 'Hello from my application'
'1 2 3 4' | Set-Content .\build\samples.txt
& $engine compute .\build\samples.txt .\build\result.txt 2
```

Sous Linux : utilisez `tools/check.sh` et `build/linux-clang/examples/Debug/cyeip-engine-reference`. Le fichier transformé contient `2`, `4`, `6`, `8` ; la RMS vaut environ `5.47722557505`.

Mode hôte : `cyeip-engine-reference --serve --listen 0.0.0.0:7777`. Placez le jeton affiché dans la variable `CYEIP_TOKEN` du client et passez l'empreinte du certificat hôte à `--fingerprint`. Le manuel fournit les instructions TLS et de boucle locale complètes. La sortie indique le véritable fournisseur pour distinguer l'exécution distante d'un repli local.

Pour un serveur de modèles, adaptez [service.example.json](service.example.json), puis lancez `cyeip-engine-reference --cyeip-config examples/engine-reference/service.example.json chat "Hello"`. Le point d'accès et le modèle doivent déjà exister ; CyEIP ne les installe pas. Un service authentifié peut utiliser `"apiKey": "env:MYAPP_API_KEY"`.

Adaptez l'espace de noms des capacités, l'identité applicative, la validation, le catalogue de modèles, les adaptateurs moteur et l'ordonnanceur de périphérique. Gardez les objets moteur et handles GPU hors des requêtes/résultats. Mettez l'interface à jour dans les callbacks livrés par `Runtime::poll()` ou le dispatcher applicatif.
