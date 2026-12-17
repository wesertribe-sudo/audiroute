# So funktioniert Audio Router

Audio Router verbindet jedes aktive Windows-Aufnahmegerät (z. B. Mikrofon, Line-In oder USB-Audiointerface) mit einem unabhängig gewählten Wiedergabeausgang. Die Electribe ist ein mögliches Quellgerät. Die App verwendet dafür WASAPI, Windows' native Audio-Schnittstelle. Line-In wird nur angezeigt, wenn der installierte Treiber ihn Windows als Aufnahmegerät bereitstellt.

## Vorteile im Alltag

- **Ohne DAW schnell hören:** Eingang und Ausgang auswählen, **Start** drücken und das Signal direkt mithören. Es ist kein Projekt und kein zusätzlicher Audio-Host nötig.
- **Eingang und Ausgang frei kombinieren:** Ein Line-In oder Interface kann unabhängig auf Kopfhörer, Lautsprecher oder einen anderen Windows-Ausgang geroutet werden.
- **Mit Discord und Systemton nutzbar:** WASAPI Shared erlaubt Windows, Audio Router, Discord und weitere Anwendungen auf demselben Wiedergabeendpunkt zu mischen.
- **Bearbeitung nach Zweck trennen:** EQ und Limiter lassen sich unabhängig für Wiedergabe und Aufnahme zuschalten. So kann etwa das Monitoring geformt werden, während die Aufnahmekopie unbearbeitet bleibt.
- **Format und Verluste nachvollziehen:** Die Oberfläche zeigt die verwendeten Raten und Puffer sowie WASAPI-Streamlatenz-Angaben. Aufnahmequeue-Verluste und gemeldete Capture-Unterbrechungen werden ausgewiesen.
- **Lange Aufnahme ohne wachsenden RAM-Bedarf:** Float-WAV-Segmente werden von einem separaten Writer geschrieben. Die vorallokierte Queue bleibt gleich groß; die benötigte Datenträgerkapazität steigt weiterhin linear mit der Zeit.

Die Vorteile gelten innerhalb der dokumentierten Grenzen: Shared Mode und Treiber bestimmen verfügbare Formate und Verzögerung; Sampleratenumwandlung ist nicht bitperfekt. Die Anwendung verspricht weder Null-Latenz noch eine verlustfreie zwölfstündige Aufnahme auf beliebiger Hardware. Prüfe Status, Queue-Verluste, Capture-Flags und freien Speicher für den jeweiligen Einsatz.

## Signalweg

```text
Line-In / Aufnahmegerät
        │ WASAPI Shared, Float32 Stereo
        ▼
                    ├─► EQ Wiedergabe (optional) ─► Sampleratenwandler ─► Limiter Wiedergabe (optional) ─► WASAPI-Ausgang
                    └─► EQ Aufnahme (optional) ───► Limiter Aufnahme (optional) ─► Aufnahmequeue ─► Float-WAV

WASAPI-Ausgang ─► Windows-Audio-Engine ─► Mischung mit Discord/Systemaudio ─► Lautsprecher
```

Die Eingangs- und Ausgangsgeräte werden getrennt ausgewählt. **Start** öffnet beide Streams, **Stopp** beendet sie. **Aktualisieren** liest die aktiven Windows-Aufnahme- und Wiedergabeendpunkte erneut ein und stoppt eine laufende Route.

Die Streams laufen im **Shared-Modus**. Dadurch können mehrere Anwendungen denselben Ausgang verwenden; Windows mischt ihre Audioströme. Um die Electribe und Discord gemeinsam zu hören, muss in Discord derselbe Wiedergabeausgang ausgewählt sein wie in Audio Router. Shared Mode erlaubt anderen Anwendungen den Zugriff, solange der Gerätetreiber den angeforderten Stream unterstützt. Der Treiber und die Windows-Audioeinstellungen bestimmen, welche Formate möglich sind.

## Sampleraten und Format

Vor dem Start fragt die App bei beiden Endpunkten nach, welche Float32-Stereoformate sie akzeptieren. In der Formatübersicht werden außerdem ausgewählte Raten, Kanalzahlen und Sampleformate angezeigt. Die Abfrage deckt eine definierte Auswahl üblicher Sampleraten und Mono/Stereo mit Float32 oder PCM16 ab; sie ist keine vollständige Liste aller denkbaren Treiberformate.

**Abweichende Raten wandeln** ist standardmäßig aktiviert:

1. Die App verwendet für den Eingang eine von diesem Gerät akzeptierte Samplerate und für den Ausgang eine von jenem Gerät akzeptierte Samplerate.
2. Sind beide Raten gleich, wird kein Sampleratenfilter dazwischengeschaltet. Eine kleine Taktkorrektur kann den laufenden Pufferstand ausgleichen, weil getrennte Geräte minimal unterschiedlich schnell laufen können.
3. Sind die Raten verschieden, wandelt ein vorberechneter 64-Tap-FIR-Filter das Eingangssignal im Audiothread auf die Ausgangsrate. Beim Herunterrechnen begrenzt der Filter zugleich Frequenzanteile oberhalb der neuen Nyquist-Grenze. Das ist eine digitale Umrechnung, also kein bitgenauer Durchlauf.

Ist **Abweichende Raten wandeln** ausgeschaltet, verlangt die App eine gemeinsame, von beiden Endpunkten akzeptierte Float32-Stereo-Rate. Gibt es keine, startet die Route mit einer verständlichen Fehlermeldung nicht. Die Statuszeile zeigt die verwendete Eingangs- und Ausgangsrate sowie die tatsächlichen WASAPI-Puffergrößen und gemeldeten Stream-Latenzen.

## Puffer, Latenz und Rechenlast

Die Auswahl 5/10/20 ms ist die an WASAPI übergebene Pufferanforderung und zugleich der Zielwert des internen Eingangs-FIFOs. Der Treiber darf einen anderen Puffer anlegen. Die Statuszeile zeigt deshalb die tatsächlich angelegte Größe als Capture-/Render-Frames sowie die daraus berechnete Dauer. Diese Framezahlen sind Pufferkapazitäten; sie sind nicht automatisch vollständig gefüllt.

Nach erfolgreicher Initialisierung fragt die App `IAudioClient::GetStreamLatency` für Ein- und Ausgang ab. Microsoft beschreibt diesen Wert als maximale Stream-Latenz: Aufnahme vom Eingang bis zum Zeitpunkt, zu dem die App die Daten lesen kann; Wiedergabe vom Schreiben in den Endpunktpuffer bis zum Hören am Ausgang. Die App zeigt diese Werte getrennt an; wenn ein Treiber die Abfrage nicht unterstützt, erscheint `n/a`.

Eine grobe Ende-zu-Ende-Budgetabschätzung ist:

```text
Latenz ≈ gemeldete Capture-Streamlatenz
       + internes FIFO (Zielwert etwa 5 / 10 / 20 ms)
       + FIR-Gruppenlaufzeit (nur bei unterschiedlichen Raten: 32 / Eingangsrate)
       + Limiter-Lookahead (nur im aktivierten Signalweg: 0 bis 10 ms)
       + gemeldete Render-Streamlatenz
       + nicht gemessene Treiber-, Geräte- und analoge Wandlungsanteile
```

Beispiel bei 48 kHz Eingang, 44,1 kHz Ausgang und 10-ms-Puffer: Der interne Zielpuffer trägt ungefähr 10 ms bei; der zentrierte 64-Tap-FIR hat eine Gruppenlaufzeit von rund 32/48.000 s, also 0,67 ms. Hinzu kommen die in der App angezeigten Capture- und Render-Streamlatenzen sowie nicht separat bekannte Geräte- und Analoganteile. Das ist eine Abschätzung aus Parametern, **keine gemessene Round-Trip-Latenz**. Die beiden `GetStreamLatency`-Werte sind Treiber-/Windows-Angaben, keine Messung vom Eingang bis zum Lautsprecher. Die tatsächliche Laufzeit kann je nach Gerät und Treiber abweichen. Microsoft beschreibt [`GetStreamLatency`](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient-getstreamlatency) als maximale Streamlatenz; [`GetBufferSize`](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient-getbuffersize) meldet die Pufferkapazität in Frames. Eine Kapazität ist nicht gleich der tatsächlich gefüllten Warteschlange.

Der Weg ist für geringe Verzögerung ausgelegt: eventgesteuerte WASAPI-Puffer, begrenzte vorallokierte Ringe und keine Datei-I/O, Speicherallokation oder Locks im Audioworker. Bei gleichen Raten läuft kein großer Sampleratenfilter. Bei unterschiedlichen Raten fallen 64 FIR-Taps pro Ausgangsframe und Kanal an; hinzu kommen sieben Biquad-Bänder pro aktivem EQ-Pfad. Der aktive Limiter ergänzt kanalgekoppelte Peak-Erkennung und Gainregelung pro Sample sowie bis zu 10 ms Vorhaltepuffer. Das ist eine feste Rechenlast, aber es wurde kein CPU-Benchmark durchgeführt. Der Audiothread registriert sich nicht bei MMCSS; sehr kleine Puffer können deshalb unter hoher Systemlast oder ungünstigen Treibern knacksen. Größere Puffer verringern das Ausfallrisiko, erhöhen aber das FIFO-Latenzbudget. Windows-Geräteperioden und USB-/Interface-Puffer können den kleinsten erreichbaren Wert begrenzen.

Wenn Capture- und Render-Ereignis gleichzeitig anstehen, bedient der Audioworker zuerst den Render-Ausgang. Falls das interne Wiedergabe-FIFO dennoch kurz leerläuft, fährt eine 3-ms-Rampe den Ausgang weich in die Stille und beim Eintreffen neuer Samples wieder hoch. Das verhindert abrupte Pegelsprünge bei kurzen Leerlaufphasen, kann längere Dropouts oder Treiberknackser aber nicht verbergen. Falls Knackser auftreten, zuerst den Puffer auf 20 ms erhöhen und prüfen, ob CPU-Last, Gerätekonfiguration oder Treiberperioden die Ursache sind. Die WAV-Aufnahme kommt aus dem getrennten Capture-/Writer-Pfad und kann deshalb sauber sein, obwohl der Wiedergabeausgang wegen seines eigenen Puffers hörbar aussetzt.

## Live-Equalizer

Der EQ hat sieben parametrische Peaking-Bänder. Die Kurve zeigt die kombinierte Frequenzantwort von 20 Hz bis 20 kHz. Jedes Band hat Frequenz, Gain und Q:

- Punkt horizontal ziehen: Mittenfrequenz des Bands ändern.
- Punkt vertikal ziehen: Gain von −18 bis +18 dB ändern.
- Punkt auswählen und Mausrad drehen: Q und damit die Bandbreite ändern.

Die sieben Punkte sind standardmäßig bei 60, 150, 400, 1.000, 2.500, 6.000 und 12.000 Hz auf 0 dB. Der Audiothread berechnet daraus Peaking-Biquads. Frequenz und Q werden logarithmisch, der Gain linear über Audiopuffer mit etwa 100 ms Zeitkonstante geglättet. Der trockene/gefilterte Anteil wird pro Sample mit etwa 20 ms Zeitkonstante überblendet, um Klicks beim Aktivieren oder Deaktivieren zu verringern. Das mindert abrupte Parameteränderungen, garantiert aber nicht, dass jede Kombination und jeder Treiber klickfrei ist.

**EQ auf Wiedergabe** und **EQ auf Aufnahme** sind unabhängig schaltbar. Wiedergabe-EQ liegt vor Sampleratenwandlung und Ausgangspuffer. Aufnahme-EQ bearbeitet eine getrennte Eingangskopie vor der Aufnahmequeue. Damit kann die Aufnahme EQ enthalten, während die Wiedergabe trocken bleibt, oder umgekehrt. Bei ausgeschaltetem EQ für einen Pfad werden dessen Samples unverändert am EQ vorbei geleitet.

Der EQ verarbeitet Float32-Stereo. Starke positive Verstärkung kann den digitalen Pegel über 0 dBFS treiben und hörbare Verzerrungen verursachen, wenn der optionale Limiter für diesen Signalweg ausgeschaltet ist. Klicks können außerdem entstehen, wenn Windows oder der Gerätetreiber Audiopuffer nicht rechtzeitig bedient. Shelving- und Passfilter, Spektrum-Analyzer, Presets und automatisches Pegel-Matching gibt es nicht.

## Optionaler Limiter

Der Limiter ist unabhängig für **Wiedergabe** und **Aufnahme** aktivierbar. Beide Zweige verwenden dieselben Reglereinstellungen, aber getrennte Detektoren, Gain-Hüllkurven und Verzögerungsspeicher. Er arbeitet mit kanalgekoppelter Stereo-Peakerkennung: ein lauter Ausschlag auf einer Seite reduziert den Gain beider Seiten.

Die Regler sind:

Die Regler und wichtigen Auswahlfelder besitzen Hover-Erklärungen: Halte den Mauszeiger kurz auf einem Bedienelement, um dessen Funktion und Auswirkungen zu sehen. Bei den Limiter-Reglern erläutert der Hinweis insbesondere Threshold, Attack, Release, Lookahead und Ceiling.

- **Input gain:** −12 bis +18 dB vor der Erkennung.
- **Threshold:** −36 bis 0 dBFS; oberhalb der Schwelle setzt die Kompressionskennlinie ein.
- **Ratio:** 2:1 bis 20:1; bestimmt, wie stark Pegel oberhalb des Thresholds reduziert werden. 20:1 ist der Standard.
- **Soft knee:** 0 bis 12 dB weicher Übergang um den Threshold.
- **Attack:** 0 bis 20 ms; 0 bedeutet sofortige Gain-Absenkung.
- **Release:** 10 bis 500 ms bis sich die Gain-Reduktion erholt.
- **Lookahead:** 0 bis 10 ms vorausblickendes Peak-Fenster und entsprechende Verzögerung des bearbeiteten Signals.
- **Output gain:** −12 bis +12 dB nach der Gain-Regelung.
- **Ceiling:** −12 bis 0 dBFS als absolute Sample-Peak-Grenze hinter dem Output-Gain.

Bei jedem Programmstart werden die Standardwerte neu geladen: Input 0 dB, Threshold −6 dBFS, Ceiling −1 dBFS, Ratio 20:1, Attack 1 ms, Release 100 ms, Lookahead 3 ms, Knee 3 dB und Output 0 dB. Wiedergabe- und Aufnahme-Limiter starten beide **aus**; die Oberfläche kennzeichnet den Zustand und zeigt die Werte der Standardkonfiguration. Änderungen gelten bis zum Schließen der Anwendung und werden nicht gespeichert. Parameteränderungen werden im Audioworker geglättet. Das Aktivieren oder Deaktivieren blendet den bearbeiteten Pfad über 5 ms ein beziehungsweise aus. Im Dauerzustand ohne aktivierten Limiter läuft das Signal unverändert daran vorbei. Die Anzeige `GR` zeigt die aktuelle Gain-Reduktion in dB.

Die Wiedergabebegrenzung liegt **nach** dem Sampleratenwandler, die Aufnahmebegrenzung nach dem Aufnahme-EQ und vor der Aufnahmequeue. Aktivierter Lookahead fügt im jeweils bearbeiteten Signalweg bis zu 10 ms Verzögerung hinzu; beim Beginn einer Aufnahme kann dessen Anfang entsprechend kurz mit Stille gefüllt sein, weil der Limiter keinen Ton aus der Zeit vor dem Aufnahmestart übernehmen soll. Bei ausgeschaltetem Limiter wird der trockene EQ-Ausgang direkt weitergereicht und erhält keine Lookahead-Verzögerung.

Das Ceiling ist eine harte Grenze für digitale **Samplewerte**, keine True-Peak-Garantie. Zwischen Samples rekonstruierte Peaks können höher liegen, weil kein Oversampling-True-Peak-Meter oder True-Peak-Limiter eingebaut ist. Die harte Begrenzung kann hörbar verzerren, wenn Attack/Lookahead zu kurz sind, sehr hohe Input-/Output-Verstärkung gewählt wird oder starke Übersteuerung anliegt. Ein Limiter ersetzt weder korrekt eingepegelte Hardware noch einen True-Peak-Mastering-Limiter.

## Pegelanzeige

Rechts unten zeigt die Anzeige Stereo-Peak und RMS in dBFS: `IN` liegt vor EQ und Aufnahme-Limiter, `OUT` liegt nach Wiedergabe-Sampleratenwandlung und Wiedergabe-Limiter. Peak ist der höchste Samplewert des zuletzt verarbeiteten WASAPI-Pakets; RMS wird über dessen Frames berechnet und für die Anzeige geglättet. Die Anzeige verändert das Signal nicht. Sie ist kein LUFS-/EBU-R128-Lautheitsmesser und kein True-Peak-Meter. Limiter-Gain-Reduction wird separat im Limiter-Bereich angezeigt.

## Aufnahme und aufgezeichnete Daten

Mit **Aufnahme ...** wählst du einen Basisnamen; die App erzeugt fortlaufend `Basisname_0001.wav`, `Basisname_0002.wav` usw. WASAPI liefert der App Float32-Stereoframes an der ausgehandelten Eingangsrate. Ein Frame enthält zwei 32-Bit-Gleitkommawerte (links/rechts), also 8 Byte. Die Datei ist IEEE Float WAV, 32 Bit, 2 Kanäle. Die Aufnahme bleibt auf der Eingangsrate und wird nicht auf die Wiedergaberate umgerechnet.

Bei 48 kHz sind es 48.000 Frames/s, 384.000 Byte/s bzw. etwa 23,0 MB/min. Bei 44,1 kHz sind es 352.800 Byte/s bzw. etwa 21,2 MB/min. Eine Datei wird bei knapp 2 GiB Daten automatisch abgeschlossen, damit WAV/RIFF-kompatible Einzeldateien entstehen. Bei 48 kHz enthält ein Segment etwa 1 Stunde 33 Minuten; bei 192 kHz etwa 23 Minuten.

Der Audiothread kopiert Frames in eine vorallokierte 10-Sekunden-SPSC-Queue. Bei 48 kHz benötigt diese Queue etwa 3,84 MB, bei 192 kHz etwa 15,36 MB. Die Größe ist fest und wächst nicht mit der Aufnahmedauer. Der Writer verwendet zusätzlich einen festen 32-KiB-Arbeitspuffer. Ein separater Writer-Thread schreibt und finalisiert die Datei; langsame Datenträgerzugriffe halten deshalb den Audiothread nicht an. Wird die Queue trotz zehn Sekunden Reserve voll, zählt die App die verworfenen Frames. Beim Stoppen wartet der Writer auf die Bestätigung, dass der Audioworker keine weiteren Frames mehr einreihen kann, und schreibt dann die Queue leer, bevor er den WAV-Header finalisiert. Eine abgeschlossene Aufnahme ohne Queueverluste bedeutet, dass die App alle in ihre Queue eingereihten Frames geschrieben hat; es ist keine Garantie gegen Verluste vor WASAPI, im Treiber oder in der Hardware.

WASAPI kann bei Capture-Paketen `DATA_DISCONTINUITY` oder `TIMESTAMP_ERROR` melden. Die App zählt diese Flags während der Aufnahme und zeigt die Werte an. Das sind Hinweise auf mögliche Lücken oder unzuverlässige Paketzeitstempel; die App kann fehlende Samples daraus nicht rekonstruieren oder unbemerkt korrigieren.

Der Aufnahmepfad bekommt das Eingangssignal vor dem Wiedergabe-Sampleratenwandler. **EQ auf Aufnahme** wendet denselben 7-Band-EQ auf eine eigene Signalkopie an. Ist der EQ aus, ist die Aufnahme bezüglich EQ unbearbeitet; ein separat aktivierter Aufnahme-Limiter bearbeitet sie weiterhin. Segmentdateien liegen knapp unter 2 GiB und heißen fortlaufend `_0001.wav`, `_0002.wav` usw. Eine bestehende Datei wird nie überschrieben. Bei 48 kHz braucht 12 Stunden Float32-Stereo ungefähr 16,6 GB Speicherplatz; bei 44,1 kHz etwa 15,2 GB, bei 192 kHz etwa 66,4 GB. Das ist keine Garantie für zwölf Stunden: freier Speicher, dauerhaft ausreichende Schreibgeschwindigkeit, stabile Geräte und Treiber sind erforderlich. Bei vollem Datenträger oder Gerätefehler endet die Aufnahme mit Fehlerstatus.

## Bedienablauf

1. Wähle ein aktives **Audioeingang**-Gerät (z. B. Line-In, Mikrofon oder USB-Interface) und unabhängig davon den gewünschten **Audioausgang**.
2. Lass **Abweichende Raten wandeln** an, wenn Geräte verschiedene Raten verwenden, oder schalte die Option aus, um nur eine gemeinsame Rate zuzulassen.
3. Aktiviere bei Bedarf **EQ auf Wiedergabe** und/oder **EQ auf Aufnahme** und forme die Kurve durch Ziehen der Bandpunkte. Wähle den Puffer und drücke **Start**. Prüfe in der Statuszeile die aktiven Geräteparameter.
4. Aktiviere den Limiter nach Bedarf getrennt für Wiedergabe und/oder Aufnahme. Stelle Input gain, Threshold, Ratio, Ceiling, Attack, Release, Lookahead, Soft knee und Output gain ein. Kontrolliere die GR-Anzeige; vermeide dauerhaft starke Gain-Reduktion und achte auf genügend Lookahead für kurze Spitzen.
5. Für Discord wähle in dessen Audioeinstellungen denselben Wiedergabeausgang.
6. Für eine Datei drücke **Aufnahme …**, wähle den Speicherort und danach **Aufnahme stoppen**. Warte, bis die Oberfläche den Abschluss meldet, bevor du die App schließt.
