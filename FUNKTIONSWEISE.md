# So funktioniert Audio Router

Audio Router verbindet jedes aktive Windows-Aufnahmegerät (z. B. Mikrofon, Line-In oder USB-Audiointerface) mit einem unabhängig gewählten Wiedergabeausgang. Die Electribe ist ein mögliches Quellgerät. Die App verwendet dafür WASAPI, Windows' native Audio-Schnittstelle. Line-In wird nur angezeigt, wenn der installierte Treiber ihn Windows als Aufnahmegerät bereitstellt.

## Signalweg

```text
Line-In / Aufnahmegerät
        │ WASAPI Shared, Float32 Stereo
        ▼
Eingangspuffer ──► EQ Wiedergabe (optional) ──► Sampleratenwandler ──► WASAPI-Ausgangspuffer
                                                          │
                                                          ▼
                                                 Windows-Audio-Engine
                                                          │
                                     Discord + Audio Router werden gemischt
                                                          ▼
                                                    Lautsprecher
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
       + gemeldete Render-Streamlatenz
       + nicht gemessene Treiber-, Geräte- und analoge Wandlungsanteile
```

Beispiel bei 48 kHz Eingang, 44,1 kHz Ausgang und 10-ms-Puffer: Der interne Zielpuffer trägt ungefähr 10 ms bei; der zentrierte 64-Tap-FIR hat eine Gruppenlaufzeit von rund 32/48.000 s, also 0,67 ms. Hinzu kommen die in der App angezeigten Capture- und Render-Streamlatenzen sowie nicht separat bekannte Geräte- und Analoganteile. Das ist eine Abschätzung aus Parametern, **keine gemessene Round-Trip-Latenz**. Die beiden `GetStreamLatency`-Werte sind Treiber-/Windows-Angaben, keine Messung vom Eingang bis zum Lautsprecher. Die tatsächliche Laufzeit kann je nach Gerät und Treiber abweichen. Microsoft beschreibt [`GetStreamLatency`](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient-getstreamlatency) als maximale Streamlatenz; [`GetBufferSize`](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient-getbuffersize) meldet die Pufferkapazität in Frames. Eine Kapazität ist nicht gleich der tatsächlich gefüllten Warteschlange.

Der Weg ist für geringe Verzögerung ausgelegt: eventgesteuerte WASAPI-Puffer, ein begrenztes vorallokiertes FIFO und keine Datei-I/O oder Locks im Audiothread. Bei gleichen Raten läuft kein großer Sampleratenfilter. Bei unterschiedlichen Raten fallen 64 FIR-Taps pro Ausgangsframe und Kanal an; hinzu kommen sieben Biquad-Bänder pro aktivem Signalpfad. Das ist eine feste, begrenzte Rechenlast, aber es wurde kein CPU-Benchmark durchgeführt. Der Audiothread registriert sich nicht bei MMCSS; sehr kleine Puffer können deshalb unter hoher Systemlast oder ungünstigen Treibern knacksen. Größere Puffer verringern das Ausfallrisiko, erhöhen aber das FIFO-Latenzbudget. Windows-Geräteperioden und USB-/Interface-Puffer können den kleinsten erreichbaren Wert begrenzen.

## Live-Equalizer

Der EQ hat sieben parametrische Peaking-Bänder. Die Kurve zeigt die kombinierte Frequenzantwort von 20 Hz bis 20 kHz. Jedes Band hat Frequenz, Gain und Q:

- Punkt horizontal ziehen: Mittenfrequenz des Bands ändern.
- Punkt vertikal ziehen: Gain von −18 bis +18 dB ändern.
- Punkt auswählen und Mausrad drehen: Q und damit die Bandbreite ändern.

Die sieben Punkte sind standardmäßig bei 60, 150, 400, 1.000, 2.500, 6.000 und 12.000 Hz auf 0 dB. Der Audiothread berechnet daraus Peaking-Biquads. Frequenz und Q werden logarithmisch, der Gain linear über Audiopuffer mit etwa 100 ms Zeitkonstante geglättet. Der trockene/gefilterte Anteil wird pro Sample mit etwa 20 ms Zeitkonstante überblendet, um Klicks beim Aktivieren oder Deaktivieren zu verringern. Das mindert abrupte Parameteränderungen, garantiert aber nicht, dass jede Kombination und jeder Treiber klickfrei ist.

**EQ auf Wiedergabe** und **EQ auf Aufnahme** sind unabhängig schaltbar. Wiedergabe-EQ liegt vor Sampleratenwandlung und Ausgangspuffer. Aufnahme-EQ bearbeitet eine getrennte Eingangskopie vor der Aufnahmequeue. Damit kann die Aufnahme EQ enthalten, während die Wiedergabe trocken bleibt, oder umgekehrt. Bei ausgeschaltetem EQ für einen Pfad werden dessen Samples unverändert am EQ vorbei geleitet.

Der EQ verarbeitet Float32-Stereo. Starke positive Verstärkung kann den digitalen Pegel über 0 dBFS treiben und hörbare Verzerrungen verursachen; die Anwendung hat keinen Limiter. Klicks können außerdem entstehen, wenn Windows oder der Gerätetreiber Audiopuffer nicht rechtzeitig bedient. Shelving- und Passfilter, Spektrum-Analyzer, Presets und automatisches Pegel-Matching gibt es nicht.

## Aufnahme und aufgezeichnete Daten

Mit **Aufnahme ...** wählst du einen Dateinamen. WASAPI liefert der App Float32-Stereoframes an der ausgehandelten Eingangsrate. Ein Frame enthält zwei 32-Bit-Gleitkommawerte (links/rechts), also 8 Byte. Die Datei ist IEEE Float WAV, 32 Bit, 2 Kanäle. Die Aufnahme bleibt auf der Eingangsrate und wird nicht auf die Wiedergaberate umgerechnet.

Bei 48 kHz sind es 48.000 Frames/s, 384.000 Byte/s bzw. etwa 23,0 MB/min. Bei 44,1 kHz sind es 352.800 Byte/s bzw. etwa 21,2 MB/min. Die WAV/RIFF-Datei ist auf knapp 4 GiB begrenzt; bei 48 kHz entspricht das etwa 3 Stunden und 6 Minuten.

Der Audiothread kopiert Frames in eine vorallokierte 10-Sekunden-SPSC-Queue. Bei 48 kHz benötigt diese Queue etwa 3,84 MB. Ein separater Writer-Thread schreibt und finalisiert die Datei; langsame Datenträgerzugriffe halten deshalb den Audiothread nicht an. Wird die Queue trotz zehn Sekunden Reserve voll, zählt die App die verworfenen Frames. Eine abgeschlossene Aufnahme ohne gemeldete Queueverluste bedeutet, dass die App alle eingereihten Frames geschrieben hat; es ist keine Garantie gegen Verluste vor WASAPI, im Treiber oder in der Hardware.

Der Aufnahmepfad bekommt das Eingangssignal vor dem Wiedergabe-Sampleratenwandler. **EQ auf Aufnahme** wendet denselben 7-Band-EQ auf eine eigene Signalkopie an. Ist die Option aus, wird die Aufnahme trocken gespeichert. WAV/RIFF-Größenlimit und Datei-/Datenträgerfehler werden in der Oberfläche gemeldet.

## Bedienablauf

1. Wähle ein aktives **Audioeingang**-Gerät (z. B. Line-In, Mikrofon oder USB-Interface) und unabhängig davon den gewünschten **Audioausgang**.
2. Lass **Abweichende Raten wandeln** an, wenn Geräte verschiedene Raten verwenden, oder schalte die Option aus, um nur eine gemeinsame Rate zuzulassen.
3. Aktiviere bei Bedarf **EQ auf Wiedergabe** und/oder **EQ auf Aufnahme** und forme die Kurve durch Ziehen der Bandpunkte. Wähle den Puffer und drücke **Start**. Prüfe in der Statuszeile die aktiven Geräteparameter.
4. Für Discord wähle in dessen Audioeinstellungen denselben Wiedergabeausgang.
5. Für eine Datei drücke **Aufnahme …**, wähle den Speicherort und danach **Aufnahme stoppen**. Warte, bis die Oberfläche den Abschluss meldet, bevor du die App schließt.
