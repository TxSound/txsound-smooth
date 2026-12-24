# TxSound Smooth

Supresor dinámico de resonancias (referencia de comportamiento: soothe), didáctico, de la suite TxSound.
VST3 para Windows, fabricante **TxSound**, código `Txsm`, producto de licencia `smooth`.

![Asistente](docs-captura.png)

## Qué hace
En cada instante compara cada zona del espectro con lo que la rodea; lo que sobresale (una resonancia,
un pitido, una zona áspera) se atenúa solo mientras sobresale.

- **Motor STFT**: FFT de 2048 puntos a 44,1/48 kHz (4096 a 88,2/96), raíz de Hann, salto N/8.
  Latencia fija de N muestras (42,7 ms a 48 kHz), comunicada al host.
- **Detector**: exceso = potencia en una ventana fina (Nitidez, de 1/3 a 1/24 de octava) frente a la
  potencia media en una octava sin la zona central. En potencia (no en dB) para que los valles entre
  armónicos no hundan la referencia.
- **Mandos**: Profundidad, Selectividad, Nitidez, Ataque, Release, Zona (desde/hasta, con flancos de 1/3 oct.),
  Carácter (suave/duro), Detección (interna / llave externa), Estéreo (L/R, Mid/Side, Solo Mid, Solo Side) y
  Enlace, Delta (escuchar lo que se quita), Mezcla (seca alineada) y Salida.
- **Curva de énfasis**: 6 nodos (estante de graves, 4 campanas, estante de agudos) que suben o bajan la
  sensibilidad del detector por zonas; se arrastran en el espectro (rueda = Q, doble clic = 0 dB).
- **Asistente** (pestaña): fuente (locución, voz cantada, guitarras, platos, piano, bus) y objetivo
  (transparente, equilibrado, marcado); Aprender (captura estéreo, hasta 45 s) o archivo (hasta 2 min).
  Detecta resonancias y las clasifica en **fijas** (mejor una EQ) o **móviles** (trabajo de Smooth), mide la
  fundamental de las voces y las sibilantes, propone zona, selectividad, nitidez, profundidad, carácter,
  tiempos, estéreo y énfasis, y lo **verifica por simulación** (aspereza p99 que queda, reducción media,
  cambio en agudos). Tarjetas con Medido / Propuesta / Por qué, punto naranja en los mandos y propuesta
  dibujada en el espectro. Reglas editables en `Documentos/TxSound/Smooth/Asistente/perfiles.json`.
- **Modo alumno**: oculta propuesta y resonancias; el alumno marca en el espectro lo que oye (hasta 6
  marcas), ajusta Smooth y pulsa «Comparar con mi ajuste»: marcas frente a lo detectado (1/6 oct.),
  cada mando frente a la propuesta (✓ / ~ / ✗) y el resultado medido de su ajuste.
- **Analizador** (pestaña, de txsound-common): respuesta y fase, armónicos, transferencia y dinámica.
- 9 presets explicados y ayuda contextual de todos los controles (`Resources/help/es.json`).

## Pruebas
`Tests/SmoothTests.cpp` (motor, a 44,1/48/96 kHz): nulo con profundidad 0 (−134 dB), latencia medida =
comunicada, resonancia móvil atenuada sin tocar el resto, salida + delta = entrada, zona, énfasis, mezcla 0 %,
ruido rosa casi intacto, llave externa, Solo Side / Solo Mid, enlace, silencio, tiempos de release.

`Tests/AssistantTests.cpp`: voz sintética con resonancia móvil (3,2 kHz), fija (1,2 kHz) y sibilantes;
ruido sin resonancias; estéreo ancho (propone Mid/Side); toma en silencio.

## Compilar
CI de Windows (GitHub Actions): compila, pruebas, pluginval nivel 5 con su código de salida real,
instalador **TxSound-Smooth-Instalador** y VST3.

En local: `cmake -B build -DJUCE_DIR=/ruta/a/JUCE && cmake --build build`. Capturas de la interfaz:
`-DTXSMOOTH_SNAPSHOT=ON` y `TXSmoothSnapshot <carpeta>`.

`common/` es el submódulo **txsound-common**, rama `smooth` (licencias-kit + analizador + «Sobre estos
plugins» + «Aprender»).

## Bypass

El botón **Bypass**, abajo a la izquierda de la ventana, deja pasar la entrada tal cual, con el mismo retraso que declara el plugin y sin clics al ponerlo y quitarlo. Se guarda con la sesión y se puede automatizar. Va aparte del bypass de la ranura del programa, que sigue funcionando como siempre.
