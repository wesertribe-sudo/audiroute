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

**Samplerraten wandeln** ist standardmäßig aktiviert:

1. Die App verwendet für den Eingang eine von diesem Gerät akzeptierte Samplerate und für den Ausgang eine von jenem Gerät akzeptierte Samplerate.
2. Sind beide Raten gleich, wird kein Sampleratenfilter dazwischengeschaltet. Eine kleine Taktkorrektur kann den laufenden Pufferstand ausgleichen, weil getrennte Geräte minimal unterschiedlich schnell laufen können.
3. Sind die Raten verschieden, wandelt ein vorberechneter 64-Tap-FIR-Filter das Eingangssignal im Audiothread auf die Ausgangsrate. Beim Herunterrechnen begrenzt der Filter zugleich Frequenzanteile oberhalb der neuen Nyquist-Grenze. Das ist eine digitale Umrechnung, also kein bitgenauer Durchlauf.

Ist **Samplerraten wandeln** ausgeschaltet, verlangt die App eine gemeinsame, von beiden Endpunkten akzeptierte Float32-Stereo-Rate. Gibt es keine, startet die Route mit einer verständlichen Fehlermeldung nicht. Die Statuszeile zeigt die verwendete Eingangs- und Ausgangsrate sowie die tatsächlichen WASAPI-Puffergrößen und gemeldeten Stream-Latenzen.

## Puffer und Echtzeitverarbeitung

Die Auswahl **5/10/20 ms** ist eine Pufferanforderung an WASAPI, keine garantierte Gesamtlatenz. Windows oder der Treiber können andere Puffergrößen verwenden. Treiberperioden, USB-Geräte, zusätzliche Gerätepuffer und die Systemlast beeinflussen die hörbare Verzögerung.

Die Audioverarbeitung läuft ereignisgesteuert in einem eigenen Audiothread. Zwischen Aufnahme und Wiedergabe liegt ein vorab reservierter Ringpuffer. Im Verarbeitungspfad werden keine Dateien geschrieben, keine Speicherbereiche neu angelegt und keine Locks verwendet. Bei einer Wiedergabe-Unterversorgung liefert die App Stille; bei starkem Rückstau kann der begrenzte Puffer Eingangssamples verwerfen.

## Live-Equalizer

Der EQ hat sieben parametrische Peaking-Bänder. Die Kurve zeigt die kombinierte Frequenzantwort von 20 Hz bis 20 kHz. Jedes Band hat Frequenz, Gain und Q:

- Punkt horizontal ziehen: Mittenfrequenz des Bands ändern.
- Punkt vertikal ziehen: Gain von −18 bis +18 dB ändern.
- Punkt auswählen und Mausrad drehen: Q und damit die Bandbreite ändern.

Die sieben Punkte sind standardmäßig bei 60, 150, 400, 1.000, 2.500, 6.000 und 12.000 Hz auf 0 dB. Der Audiothread berechnet daraus Peaking-Biquads. Änderungen der Frequenz, des Gains und der Bandbreite werden über mehrere Audiopuffer geglättet, damit ein Ziehen der Punkte keine abrupten Koeffizientensprünge erzeugt.

**EQ auf Wiedergabe** und **EQ auf Aufnahme** sind unabhängig schaltbar. Wiedergabe-EQ liegt vor Sampleratenwandlung und Ausgangspuffer. Aufnahme-EQ bearbeitet eine getrennte Eingangskopie vor der Aufnahmequeue. Damit kann die Aufnahme EQ enthalten, während die Wiedergabe trocken bleibt, oder umgekehrt. Bei ausgeschaltetem EQ für einen Pfad werden dessen Samples unverändert am EQ vorbei geleitet.

Der EQ verarbeitet Float32-Stereo. Bei stark positiver Verstärkung können Spitzen über 0 dBFS entstehen; die Anwendung hat keinen Limiter. Shelving- und Passfilter, Spektrum-Analyzer, Presets und automatisches Pegel-Matching gibt es nicht.

## Aufnahme

Mit **Aufnahme …** wählst du einen Dateinamen. Die App speichert die Eingangssamples vor dem Wiedergabe-Sampleratenwandler als Stereo-Float32-WAV mit der Eingangsrate. Dadurch ist die Aufnahme unabhängig davon, ob der Wiedergabeausgang eine andere Samplerate benötigt.

Der Audiothread kopiert die Samples nur in eine vorreservierte, begrenzte Queue. Ein separater Writer-Thread übernimmt Dateierstellung, Schreiben und WAV-Header-Abschluss. Langsame Festplattenzugriffe halten deshalb den Audiothread nicht an. Die Queue puffert etwa zehn Sekunden; wird sie trotzdem voll, zählt die App die verworfenen Frames und zeigt sie an. Nur wenn die Aufnahme abgeschlossen ist und kein Pufferverlust gemeldet wurde, hat die App keine Frames aus ihrer Queue verworfen. Geräte-, Treiber- oder Windows-Konvertierungen sind davon nicht ausgeschlossen.

WAV/RIFF hat ein Größenlimit von knapp 4 GiB pro Datei. Bei Erreichen des Limits wird die Datei abgeschlossen und die Oberfläche meldet es. Eine neue Aufnahme kann in einer weiteren Datei fortgesetzt werden.

## Bedienablauf

1. Wähle ein aktives **Audioeingang**-Gerät (z. B. Line-In, Mikrofon oder USB-Interface) und unabhängig davon den gewünschten **Audioausgang**.
2. Lass **Samplerraten wandeln** an, wenn Geräte verschiedene Raten verwenden, oder schalte die Option aus, um nur eine gemeinsame Rate zuzulassen.
3. Aktiviere bei Bedarf **EQ auf Wiedergabe** und/oder **EQ auf Aufnahme** und forme die Kurve durch Ziehen der Bandpunkte. Wähle den Puffer und drücke **Start**. Prüfe in der Statuszeile die aktiven Geräteparameter.
4. Für Discord wähle in dessen Audioeinstellungen denselben Wiedergabeausgang.
5. Für eine Datei drücke **Aufnahme …**, wähle den Speicherort und danach **Aufnahme stoppen**. Warte, bis die Oberfläche den Abschluss meldet, bevor du die App schließt.
