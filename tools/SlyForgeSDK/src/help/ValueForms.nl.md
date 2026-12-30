# Eigen waardenformulieren

Een SlyForge-project kan een formulier bevatten dat je in JSON definieert. Daarin bepaal je de labels, secties en invoervelden. Het formulier bewerkt een bestaand JSON-bestand in je project.

1. Selecteer het JSON-bestand en kies **Ontwerp waardenformulier** onder **Tools**.
2. Bewerk de vormgeving in JSON. Klik **Voorbeeld** om de bediening te proberen en daarna **Bewaar vormgeving**.
3. Kies **Open waardenformulier** om de waarden aan te passen. Met **Pas waarden toe** schrijf je naar het geselecteerde JSON-bestand. Bewaar het .slyn-project om beide bestanden te bewaren.

## Voorbeeld

```json
{
  "version": 1,
  "target": "data/lighting.json",
  "title": "Lighting",
  "titleNl": "Belichting",
  "fields": [
    { "path": "/light/intensity", "label": "Intensity", "labelNl": "Intensiteit",
      "widget": "slider", "min": 0, "max": 8, "step": 0.1 },
    { "path": "/mode", "label": "Mode", "choices": ["day", "night"] },
    { "path": "/shadows", "label": "Shadows", "default": true }
  ]
}
```

Elk pad verwijst naar een waarde, bijvoorbeeld /light/intensity of /lights/0/name. De waarde in de bron bepaalt of je tekst, een getal of een selectievakje krijgt. Een keuzelijst gebruikt hetzelfde type als die waarde. Een slider heeft een minimum en maximum nodig. Geef een standaardwaarde op voor een ontbrekende eigenschap. Voeg indien nodig section en help toe om velden te groeperen of uit te leggen. Gebruik labelNl, sectionNl en helpNl voor de Nederlandse teksten.

Bij de Jetpack zit al een formulier dat naar de gadget-JSON wijst. Pas het aan voor je eigen project of maak een formulier voor een JSON-bestand in een ander project. De vormgeving blijft in .slyn. De game krijgt de waarden via de gewone modexport.
