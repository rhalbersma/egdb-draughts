# Drie dammen tegen één, zwart aan zet

Drie witte dammen tegen één zwarte dam op het gewone 10x10-bord (internationale regels: lange dammen,
meerslag verplicht). Alle standen met **zwart aan zet** die zwart verliest, en waarom het voor een bewijs
zonder computer handiger is om vanuit zwart te redeneren dan vanuit wit.

Bestanden:

| bestand | inhoud |
|---|---|
| `README.md` | deze uitleg, met de tellingen |
| `controle/` | de scripts: de lijst, de controle dat S₀ gesloten is, de tellingen |
| `ring2.html` | de 21 verloren standen met de zwarte dam in ring 2, als bordjes met hun verlieslengte (open in een browser) |
| `verloren_zwart_aan_zet.txt` | (gemaakt, niet in de repo) alle verloren standen met zwart aan zet, in zes groepen, per groep van lang naar kort |

De lijst en de tellingen opnieuw maken, vanuit de map van egdb-draughts (de database van drie dammen tegen één als tekst, enkele seconden):

```bash
./build/egdb_fast --width 10 --height 10 --white 3 --black 1 --out /tmp/g31
python3 drie_tegen_een_is_gemeen/zwart_aan_zet/controle/lijst.py /tmp/g31/db_3_1.txt verloren_zwart_aan_zet.txt
python3 drie_tegen_een_is_gemeen/zwart_aan_zet/controle/closure.py /tmp/g31/db_3_1.txt any /dev/null
```

De andere scripts in `controle/` lezen de database uit `db_3_1.txt` in de huidige map, of uit het pad in `DB31`.

## Het idee: een gesloten verzameling remisestanden

Hoofdstuk 6 van Drie tegen één is gemeen bewijst remise met een verzameling S van standen met zwart aan
zet die de volgende eigenschap heeft:

> vanuit elke stand in S heeft zwart een zet waarna **elk** antwoord van wit weer een stand in S oplevert
> (of een stand waarvan we al weten dat het remise is, bijvoorbeeld na een slag een remisestand van twee tegen één).

Zo'n S noemen we *gesloten*. Staat de partij eenmaal in S, dan blijft zwart er altijd in en wint wit nooit.
Een computer is daarvoor niet nodig: het bewijs bestaat uit de beschrijving van S plus, voor elke stand in S,
een zwarte zet en een controle van alle witte antwoorden.

Het lastige is dus niet het principe maar de **grens** van S: elke stand waar het net niet lukt, moet in het
bewijs bij naam behandeld worden. Hoe meer van zulke uitzonderingen, hoe langer het bewijs. Hoofdstuk 6
telt 55 bladzijden omdat die grens groot en grillig is als je hem vanuit wit bekijkt.

Welke S? Het boek bouwt S op het idee van Sonier (La Revue Française du Jeu de Dames, september 1939; blz. 84):
verdeel het bord in vijf ringen, van de rand (ring 1) naar het midden (ring 5), en houd de zwarte dam zo veel
mogelijk in ring 3 of verder naar binnen. De verzameling remisestanden is dan: de zwarte dam in het gearceerde
gebied G van diagram 117, en wit heeft geen elementair winstprincipe en geen winstmogelijkheid als in
diagram 116. Hieronder blijkt dat die keuze de oorzaak is van de lengte van het hoofdstuk.

## Waarom zwart aan zet

De twee kanten zijn niet gelijkwaardig:

* een stand met **wit aan zet** is gewonnen zodra wit **één** goede zet heeft. Elke kans (een tempo,
  een offer, een dam die net buiten de grote lijn staat) levert een hele familie winststanden op;
* een stand met **zwart aan zet** is pas verloren als **alle** zwarte zetten verliezen. Dat is een veel
  sterkere eis; er zijn dus veel minder van zulke standen en ze zijn regelmatiger.

Het is hetzelfde spel, één ply verschoven, maar de lijst uitzonderingen die je moet opschrijven verschilt
sterk. De tellingen (alle 921.200 plaatsingen van drie witte dammen en een zwarte dam; "symmetrieklassen"
telt standen die door draaien of spiegelen over een diagonaal in elkaar overgaan als één):

| | standen | symmetrieklassen |
|---|---:|---:|
| **wit aan zet, wit wint** | 486.444 | 122.271 |
| &nbsp;&nbsp;waarvan wit niet direct kan slaan | 134.804 | 33.847 |
| &nbsp;&nbsp;waarvan geen van beiden kan slaan | 60.590 | 15.172 |
| **zwart aan zet, zwart verliest** | 40.586 | 10.303 |
| &nbsp;&nbsp;waarvan zwart niet hoeft te slaan | 17.210 | 4.340 |
| &nbsp;&nbsp;waarvan geen van beiden kan slaan | 9.932 | 2.507 |

Met zwart aan zet zijn er twaalf keer minder verloren standen dan gewonnen standen met wit aan zet, en
zes keer minder als je alleen de rustige standen telt (geen van beiden kan slaan).

## Het idee van Sonier, letterlijk genomen

Het grootste gesloten deel van "de zwarte dam blijft in ring r of verder naar binnen", over alle rustige
standen met zwart aan zet (dus wat de witte dammen ook doen; standen waarin zwart slaat en niet verliest
tellen als uitgang, zoals hieronder):

| zwarte dam in | standen | remise | grootste gesloten deel | daarvan zwart op de grote lijn |
|---|---:|---:|---:|---:|
| ring 2 of verder | 335.688 | 328.326 | 158.464 | 63.744 |
| ring 3 of verder | 170.768 | 167.804 | **400** | 192 |
| ring 4 of verder | 68.348 | 67.060 | 268 | 152 |
| ring 5 | 15.220 | 14.904 | 88 | 88 |

In ring 3 of verder staan 167.804 remisestanden, maar zwart kan er maar in 400 standen voorgoed blijven. Uit
alle andere drijft wit de zwarte dam naar ring 1 of 2, zonder dat wit daardoor wint. Elke verzameling S
waarin de zwarte dam steeds in ring 3 of verder staat (zoals G, voor zover G in ring 3 en verder ligt) is dus
niet gesloten. Een bewijs dat daarop bouwt moet bij elke stand waar wit de dam eruit drijft een uitzondering
maken, en daar gaan de bladzijden heen.

Ring 2 of verder heeft wel een groot gesloten deel. Dat deel bestaat vrijwel helemaal uit de zwarte dam op de
grote lijn, of één zet ervan af (zie "Buiten de grote lijn"). De grote lijn loopt door alle ringen, van hoek
tot hoek: de verzameling die wél werkt, gaat dwars door de ringen van Sonier heen.

## De grote lijn

Met de verloren standen met zwart aan zet op een rij wordt de structuur zichtbaar. Noem S₀:

> zwart aan zet, de zwarte dam staat op de grote lijn (46–5), er staat **geen** witte dam op de grote lijn,
> en zwart hoeft niet te slaan.

Dat zijn 83.480 standen, en **ze zijn allemaal remise**, ook de 10.604 waarin wit de zwarte dam aanvalt.
Omgekeerd: van de rustige verloren standen met de zwarte dam op de grote lijn heeft er niet één de grote
lijn vrij van witte dammen.

Wit kan S₀ op twee manieren verlaten: een dam op de grote lijn zetten, of een dam offeren zodat zwart moet
slaan. Van de 15.320 standen met de zwarte dam op een witvrije grote lijn waarin zwart moet slaan, verliest
zwart er 1.340: dat zijn de offers die werken. De vraag is dus of zwart die altijd kan ontlopen.

### S₀ is gesloten

Dat kan. Per computer gecontroleerd (alle 83.480 standen, alle zwarte zetten, alle witte antwoorden):

> vanuit **elke** stand in S₀ heeft zwart een zet **langs de grote lijn** waarna wit niet kan slaan en
> **elk** wit antwoord
> * weer een stand in S₀ oplevert, of
> * een witte dam op de grote lijn zet die zwart moet slaan, waarna zwart niet verliest (twee tegen één
>   remise, of zwart slaat alles).

Zwart hoeft de grote lijn dus nooit te verlaten. Er zijn zelfs altijd minstens twee zulke zetten: bij 96
standen precies twee, bij alle andere drie of meer. De offers die werken (de 1.340 hierboven) komen in deze
strategie nooit voor: zwart kiest steeds een veld waar wit ze niet kan uitvoeren.

Kies je per stand de zet met de minste uitgangen, dan komen er 18.710 verschillende standen voor waarin wit
een dam op de grote lijn heeft gezet en zwart slaat; daarna is het twee tegen één (in 614 van de 18.710 slaat
zwart alle witte dammen). Een bewijs zonder computer heeft dus drie delen:

1. de beschrijving van S₀ (één zin);
2. per stand een zwarte zet langs de grote lijn, met de controle dat wit dan niet kan slaan en dat een
   witte dam die van de zijkant op de grote lijn komt altijd veilig geslagen kan worden;
3. dat die slag in een remisestand van twee tegen één eindigt.

Wat dit **niet** laat zien: dat zwart de grote lijn ook bereikt. Dat is een aparte vraag, en daar gaan
groep 4 en 5 van de lijst hieronder over (de zwarte dam buiten de grote lijn).

Het controleprogramma staat in `controle/` (`closure.py`, naast `lijst.py` voor de lijst en `exits.py` voor de tellingen): het begint met S₀ en haalt herhaaldelijk de
standen weg waarvoor zwart geen goede zet heeft, tot er niets meer verandert. Hier verdwijnt er geen
enkele stand. (Ter controle van het script zelf: de verzameling van álle remisestanden met zwart aan zet is op
dezelfde manier gesloten, zoals het hoort.)

## Buiten de grote lijn

Zwart hoeft de grote lijn niet te hebben om remise te houden. Van de 528.990 rustige remisestanden met zwart
aan zet (geen van beiden kan slaan) kan zwart er 256.256 in S₀ brengen, en dat altijd in één zet: elk veld
ligt op precies één diagonaal die de grote lijn kruist. Bij de andere **272.734** houdt wit zwart voorgoed
van de grote lijn af, meestal doordat er zelf een witte dam op staat (242.302 keer), maar wit wint toch niet.

* Die 272.734 standen hangen samen: het is één gebied, geen losse eilanden. Langs zwarte en witte zetten
  kom je van elke stand bij elke andere zonder het gebied te verlaten.
* Wit op de grote lijn en zwart ernaast is bijna altijd remise: van de 235.872 rustige standen verliest zwart
  er 4.676 (2%). Staat er niemand op de grote lijn, dan verliest zwart in 8.544 van de 211.312.

Beschreven vanuit de remises is dit dus géén eenvoudig geval maar een groot, vormloos gebied. Beschreven
vanuit de **verliezen** is het wel overzichtelijk. De rustige verloren standen zitten aan de rand van het bord,
vooral rond de hoeken van de grote lijn en de dubbele hoeken. Aantal rustige verloren standen per veld van
de zwarte dam, als wit op de grote lijn staat en zwart niet:

```
    .   175     .   155     .   130     .   358     .     0
  175     .   109     .    59     .    65     .     0     .
    .   109     .    40     .    40     .     0     .   358
  155     .    40     .    38     .     0     .    65     .
    .    59     .    38     .     0     .    40     .   130
  130     .    40     .     0     .    38     .    59     .
    .    65     .     0     .    38     .    40     .   155
  358     .     0     .    40     .    40     .   109     .
    .     0     .    65     .    59     .   109     .   175
    0     .   358     .   130     .   155     .   175     .
```

### Is er een korte regel voor het gebied waar wit de grote lijn houdt?

Gezocht met dezelfde controle: neem een regel, en kijk wat het grootste gesloten deel ervan is. Een goede
regel verliest daarbij niets, of bijna niets. Uitkomst voor de rustige standen met een witte dam op de grote
lijn en de zwarte dam ernaast (235.872 standen, 231.196 remise):

| regel | standen | verloren | gesloten deel | daarvan wit op de lijn, zwart ernaast |
|---|---:|---:|---:|---:|
| alles behalve "zwart op de lijn met wit erop" | 530.664 | 13.220 | 517.444 | 231.196 |
| idem, zwarte dam niet op de rand (of in S₀) | 342.168 | 5.628 | 178.200 | 288 |
| idem, zwarte dam niet aangevallen | 443.684 | 7.676 | 768 | 400 |
| idem, niet op de rand en niet aangevallen (of in S₀) | 265.792 | 84 | 157.616 | 272 |

* De eerste regel houdt precies de remises over: het gesloten deel is "alles behalve de verloren standen".
  Dat is waar, maar het is geen korte regel; het is de lijst.
* Verbied je de zwarte dam de rand, dan blijft er van het gebied waar wit de lijn houdt niets over (288 van
  de 231.196). Zwart **heeft de rand nodig** om daar remise te houden.
* "Niet aangevallen" werkt nooit als regel: wit kan de zwarte dam altijd aanvallen, en zwart loopt dan weg.
  Een regel moet zulke standen toelaten.
* Het grote gesloten deel bij "niet op de rand" (178.200) is bijna helemaal S₀ plus de standen waarin niemand
  op de grote lijn staat en zwart er in één zet heen kan. Dat is dus geen tweede manier van remise houden,
  maar S₀ één zet eerder.

Conclusie: S₀ is de enige korte gesloten regel die we vonden. Het gebied waar wit de grote lijn houdt (één
samenhangend geheel van 272.734 remisestanden) laat zich alleen beschrijven als "alles behalve de
valstrikken". Daar blijft het wel overzichtelijk: de valstrikken zijn eindig, liggen aan de rand en in de
hoeken, en staan in groep 2, 4 en 5 van de lijst hieronder.

## De lijst

`verloren_zwart_aan_zet.txt` bevat alle 10.303 symmetrieklassen van verloren standen met zwart aan zet, één
stand per klasse, in zes groepen:

| groep | | klassen | standen |
|---|---|---:|---:|
| 0 | zwart kan niet zetten (de zwarte dam is ingesloten in de hoek) | 28 | 98 |
| 1 | zwart moet slaan en verliest daarna (een wit offer) | 5.963 | 23.376 |
| 2 | de zwarte dam staat aangevallen en kan niet ontsnappen | 1.833 | 7.278 |
| 3 | rustig, de zwarte dam op de grote lijn, maar er staat ook een witte dam op | 561 | 2.162 |
| 4 | rustig, de zwarte dam buiten de grote lijn; hij kan er wel heen, maar verliest toch | 1.799 | 7.196 |
| 5 | rustig, de zwarte dam buiten de grote lijn en hij kan er niet heen | 119 | 476 |

Groep 3 verliest altijd in 2 ply: wat zwart ook doet, wit slaat meteen. De interessante standen voor een
bewijs zijn groep 1 (de offers), groep 4 en groep 5.

Elke regel geeft de witte dammen, de zwarte dam, het aantal ply tot de winst (zwarte en witte zetten samen;
wit doet er de helft van) en de stand als FEN, bijvoorbeeld

```
W 13,19,37  Z  8  16 ply   B:WK13,K19,K37:BK8
```

De langste verloren stand met zwart aan zet is die uit het voorbeeld: 16 ply (8 witte zetten). Zwart speelt
8-26 (de beste verdediging), en wit wint pas na twee offers. De langste winst met wit aan zet duurt 15 ply.

### Hoe het berekend is

Met `egdb_fast` van egdb-draughts (de eindspeldatabase voor dammen tot en met 3 tegen 1, in 0,4 seconde
gebouwd en tegen zichzelf geverifieerd), en een kort script dat de standen indeelt en per symmetrieklasse
één stand kiest. Symmetrieën van het 10x10-bord: de draaiing over 180° en de spiegelingen over de twee
diagonalen (de grote lijn 46–5 en de lijn a10–j1 van de lichte velden).
