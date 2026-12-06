# SCAR

Il sequencer di difetti analogici di INFEED, terzo plugin del bundle con FORGE KICK e BOUNCE. Un sequencer a 16 step sul tempo del progetto: ogni step può avere una "cicatrice", un difetto che dura uno step, con la sua probabilità. Funziona su kick, loop e bus interi. VST3 e AU per macOS (Apple Silicon e Intel).

**Interfaccia (v0.1):** pagina web nel plugin (WebView, come FORGE KICK e BOUNCE): scope con quello che esce da SCAR colorato dove scatta una cicatrice, sequencer con pennelli colorati, manopole Blender in pannelli (Sequencer, Scars, Wear, Kick Guard, Output), spiegazione del controllo sotto il mouse, logo INFEED. Artwork provvisorio disegnato dal codice (la cicatrice incandescente su lamiera, schermo CRT che si rompe con l'Usura), da sostituire con l'artwork vero.

## Le cicatrici

| Cicatrice | Cosa fa |
|---|---|
| Burn | Il nastro si scalda per uno step: la saturazione sale, le alte se ne vanno, poi si raffredda |
| Splice Cut | Un taglio di nastro fatto male: buco di pochi ms, un tic, poi il pezzo riparte leggermente stonato |
| Rewind Grab | Una mano afferra la bobina: si ferma e riavvolge all'indietro accelerando, sul colpo appena passato |
| Voltage Sag | L'alimentatore cede: volume e pitch crollano di colpo e risalgono piano, come un impianto in sovraccarico |
| Ghost Echo | Un eco sporco e filtrato (1/8 puntato) che trapela come una registrazione sotto il nastro; la coda continua dopo lo step |
| Crowd Clip | L'impianto da rave al limite: il limiter pompa e il cono rompe, solo per quello step |
| Metal Fatigue | Un risonatore metallico intonato sulla Key (modi inarmonici di una lamiera); suona e si spegne da solo |

## Garanzie

- **Latenza zero**: tutto è causale, gli effetti "a nastro" leggono dal passato.
- Senza cicatrici (preset Init), con Usura a 0 e Sub Lock Off, l'uscita è identica all'ingresso, bit per bit.
- **Sub Lock**: sotto 60/90/120 Hz il segnale resta pulito e in fase, le cicatrici non toccano il sub (ricostruzione perfetta).
- **Kick Guard**: Protect Hits lascia pulito il punch di ogni kick (le cicatrici cadono tra un colpo e l'altro), Only Hits il contrario. Hat e rumble non lo fanno scattare.

## Preset

- **INFEED Scar** (suono di partenza): Burn sul 4, Ghost sull'8, Splice e Crowd sull'11 e 12, Metal sul 15, Rewind sul 16.
- **Clean Punch**: il kick resta pulito (Protect Hits + Sub Lock 90 Hz), le cicatrici vivono tra i colpi.
- **Tape Graveyard**: nastro che muore, con l'Usura che cresce in 16 battute.
- **Rave Damage**: Crowd Clip e Burn sui levare.
- **Iron Room**: Metal Fatigue e Ghost Echo.
- **Hard Break**: fill di rotture a fine battuta, Usura che cresce in 8 battute.
- **Init**: vuoto.

## Controlli

| Controllo | Cosa fa |
|---|---|
| Steps (16) | Pennello scelto + clic = dipingi lo step (di nuovo = cancella), trascina su/giù = probabilità, clic destro = lista |
| Rate | Durata di uno step: 1/32, 1/16, 1/8, 1/4 |
| Burn … Metal | Intensità di ogni cicatrice |
| Key | Nota del Metal Fatigue |
| Wear | Usura: tutto più scuro e saturo, le cicatrici più forti e più frequenti |
| Wear Build | Manual, oppure cresce da 0 a Wear in 4/8/16/32 battute e ricomincia |
| Variation | Differenze casuali tra una cicatrice e l'altra |
| Kick Guard | Off, Protect Hits, Only Hits |
| Guard Time | Quanto dura la protezione (o il bersaglio) da ogni colpo, 10–250 ms |
| Sensitivity | Sensibilità del rilevamento dei kick |
| Sub Lock | Off, 60, 90, 120 Hz |
| Mix | Dry/wet |
| Output | Volume d'uscita |
| Freeze | Tieni premuto (o il tasto F): la cicatrice del momento si ripete su ogni step. Shift+clic = bloccato |
| Scar It | Nuovo pattern casuale ma musicale (il battere resta quasi sempre pulito, le rotture sui levare e a fine battuta) |
| Clear | Spegne tutti gli step |

## Test

```
clang++ -std=c++17 -O2 -o /tmp/et tests/engine_test.cpp && /tmp/et /tmp/scar
cmake -B build -DSCAR_TESTS=ON && cmake --build build --target ScarPluginTest
```

Il test del motore scrive anche un WAV di prova per ogni cicatrice. GitHub Actions esegue i test e compila a ogni push su `main`; gli zip finiscono nel ramo `bin`.

Basato su JUCE (licenza AGPLv3 per uso non commerciale/open source).
