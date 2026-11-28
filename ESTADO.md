# Estado de Leonida

Actualizado el 28 de noviembre de 2026. Rama `exp/ladder-frame-wine`, Vulkan nativo bajo Wine en una Radeon RX 5500M. [goal.md](goal.md) conserva el contexto de la configuración inicial y la pantalla de condiciones.

## Qué funciona

- Con un perfil guardado, Leonida pasa del menú a la cinemática inicial y llega a la **pantalla de carga con personajes y fondos a color**. El fallo del recuadro oscuro quedó aislado a los atlas BC7. El shader recibía descriptores válidos, pero sus imágenes apuntaban a una reserva exclusiva de GPU, mientras que los datos estaban en la reserva CPU correspondiente.
- Adapté el emparejamiento de reservas de xcl y la actualización de texturas antes de dibujar que usa VIctory. XMem marca los cambios de sus páginas de 64 KiB. Cuando un mip está completo, el backend lee la vista correspondiente, reordena los bloques y sube los datos a Vulkan. La prueba sintética comprobó ambas vistas y leyó de vuelta los píxeles exactos. [Ruta de texturas en Vulkan](docs/d3d12_vulkan.md)
- DirectStorage escribe a través de las páginas físicas de XMem. El build de prueba integró el decodificador BCPack de VIctory-Belobug-AMD mediante `LEONIDA_BCPACK_REFERENCE_SOURCE_DIR`. Actualicé con `git pull --ff-only` las cinco referencias locales de `~/Github/refs/`, incluidas xcl y VIctory-Belobug-AMD. [DirectStorage y BCPack](docs/directstorage.md)

## Qué se verificó

- La prueba en vivo usó un perfil temporal con la configuración ya guardada y Wine en una red aislada. Mostró las ilustraciones de carga y completó **52.279 solicitudes de DirectStorage con cero errores**. Al vencer el límite de 430 segundos, el juego seguía cargando datos. La entrada al mundo queda por verificar.
- Pasaron `dstorage_test` (507 comprobaciones), `xmem_test` (213), `xg_xs_test` (28) y `d3d12_draw_test` en la RX 5500M. El último ajuste evita consultar la reserva GPU de los mips que ya se subieron. Pasó la prueba sintética de Vulkan y queda por medir en otra ejecución del juego.
- El overlay de la prueba contiene la copia preparada de `ttdb_graphics.ttpf` y dos contenedores VFX con cuatro bloques zlib convertidos a formato en bruto. La ruta local es `/tmp/leonida-mirror-live.h4ut6uyp/overlay`. El auxiliar de VFX está en `/tmp/leonida-streamed-live.v1118e/vfx-overlay.py`. El overlay, las capturas y las trazas son temporales y se guardan fuera del repositorio. [Guía de arranque](docs/boot.md)

## Qué falta para jugar

1. **Aislar la transición al mundo.** Repetir con el binario final, el mismo overlay y un perfil temporal. Registrar en qué momento cesan las lecturas y qué operación, cola o señal queda pendiente. La prueba de 430 s terminó por tiempo mientras DirectStorage seguía avanzando y usó `LEONIDA_SKIP_INT3=1` como diagnóstico. Las corridas recientes con el breakpoint activo se registran más abajo.
2. **Completar los pipelines 3D.** En la RX 5500M falta `VK_EXT_mesh_shader` y el backend devuelve `E_NOTIMPL` para los PSO de mesh y las variantes con shaders de amplificación que el juego solicita. En esa misma pasada quedaron 275 fallos de creación de PSO de compute en el slot 67 por shaders sin traducir. Hay que identificar cuáles intervienen en la transición y completar la ruta de geometría para RDNA1. `--mesh-compute` cubre la traducción y tiene un banco de pruebas. Falta conectar su salida al dibujo en el runtime. [Contrato del traductor](docs/design.md) · [Banco de pruebas de mesh como compute](runtime/test/vk_harness.cpp)
3. **Verificar que se puede jugar y medir el rendimiento.** El criterio es entrar al mundo, ver geometría y personajes 3D y mover al jugador. Durante la carga, algunos lotes tardaron cientos de milisegundos en la preparación del lado CPU. Cuando el recorrido sea repetible, medir el tiempo por cuadro frente al objetivo de 60 FPS estables. Revisar también los cortes de audio que el usuario observó en la cinemática inicial.

## Transición al mundo en Vulkan

- El nuevo control con el binario anterior aceptó A, mostró el menú y siguió procesando streaming tras perder la
  presentación. `PresentX` registró éxito en el cuadro 5.220 y `VK_ERROR_OUT_OF_DATE_KHR` a partir de la muestra
  5.280. La lectura directa del plano 8.000 devolvió negro. El proceso terminó a los 12 min 50 s con una escritura
  deliberada a la dirección cero dentro del juego, tras 53.010 solicitudes de DirectStorage sin errores. La traza
  disponible no identifica la condición que activó esa escritura.
- El runtime crea un PSO de cómputo y otro de vértices para las entradas `--mesh-compute`. La prueba
  `d3d12_mesh_compute` pasó por `DispatchMesh` y verificó 4.096 píxeles en la RX 5500M con RADV 26.3.1. La prueba
  `vk_presenter_sync` comprobó que el presentador recupera una superficie que Vulkan da por perdida durante la
  recreación del swapchain y conserva el código Vulkan de otros fallos de recreación.
- La repetición con ambos cambios mostró al menos 8.760 cuadros en el swapchain y mantuvo la ventana activa. La
  lectura Vulkan del plano 8.000 devolvió una imagen a color. Las capturas finales conservaron una imagen estática y
  queda pendiente verificar geometría del mundo. DirectStorage registró 54.000 solicitudes sin errores antes de que
  el proceso terminara a los 11 min 40 s, en la misma instrucción y con la misma pila que el control. La escritura
  deliberada a cero coincide con el patrón del watchdog que describe `docs/linux_proton.md` en Mandy. Sigue pendiente
  identificar la operación que detuvo el avance del hilo principal. La traza registró 2.118 rechazos de PSO con
  amplificación y 48 búsquedas FSPX fallidas durante el arranque. Ninguna lectura de la traza vincula esos rechazos
  con un envío de geometría de la escena.
- JueVI aplica `CopyPageMappingsBatchX` en los slots 29 y 31 de la cola según el ABI. XMem conserva los mapeos CPU
  del juego y refleja las páginas que faltan en la reserva emparejada. En la RX 5500M, las primeras 64 llamadas
  acumularon 4.774 mapeos, 698 reflejos CPU y 4.076 mapeos CPU conservados. La prueba sintética también comprobó
  que una escritura física llega a ambas vistas y actualiza el sello de la textura. En una prueba posterior, una
  fence sin señal retuvo dos listas y un remapeo entre ellas. La primera lista leyó los bytes antiguos y la segunda
  los nuevos, también al compartir una sola cola Vulkan. [Ruta de XMem y Vulkan](docs/d3d12_vulkan.md)
- Dos reglas de Mandy para cargas escalares a través de `vcc` y el SGPR de grupo de cómputo recuperaron 166 de los
  279 programas rechazados en la biblioteca local. Los 166 pasaron `spirv-val`. Con el catálogo de prueba, los
  fallos de búsqueda de shaders FSPX del arranque bajaron de 275 a 109. [Contrato del traductor](docs/design.md)
- La prueba con ambos cambios llegó a la pantalla ilustrada y seguía ahí al finalizar a los 7 min 43 s. DirectStorage
  completó 23.716 solicitudes con cero errores y `PresentX` superó las 9.420 presentaciones. DirectStorage volvió a
  avanzar tras una pausa de varios minutos. No se verificó un primer cuadro del mundo.
- Una prueba posterior con el remapeo ordenado por fence superó 64 llamadas al método y 22.958 solicitudes de
  DirectStorage sin errores. Mostró la cinemática y después produjo capturas negras mientras `PresentX` avanzaba.
  El automatismo no detectó el menú ni envió A en esa corrida, así que queda pendiente repetir con la entrada
  confirmada antes de atribuir el resultado visual al remapeo.
- La siguiente prueba sí confirmó A y mostró las ilustraciones con ese remapeo. En el manejo de páginas protegidas
  por los búferes de Vulkan, la comprobación de que otro hilo reabrió una página ahora usa el mismo bloqueo que
  vuelve a protegerla. El fallo se reprodujo con la lógica anterior bajo Wine. Cinco tandas con el cambio manejaron
  37.660 fallos de escritura esperados sin que llegaran al manejador general. Si una escritura sigue fallando,
  `--trace` registra el estado de la región y la protección vigente en el momento de consultarla.
  [Memoria de Vulkan](docs/d3d12_vulkan.md) · [Traza de arranque](docs/boot.md)
- Con la corrección de memoria y el catálogo anterior, el menú aceptó A a los 67 s. A los 16 min 41 s, el límite
  del ensayo, DirectStorage había completado 43.739 solicitudes sin errores y el juego seguía mostrando las
  ilustraciones tras al menos 17.340 presentaciones. La traza no registró excepciones. Sigue pendiente comprobar
  la entrada al mundo.
- Las reglas de Mandy para `s_bitreplicate_b64_b32` y `s_flbit_i32_b64` recuperaron otros 31 programas de cómputo.
  En la muestra de 279 programas, el total subió de 166 a 197 y todos pasaron `spirv-val`. Los 31 corresponden a
  búsquedas fallidas distintas de la última traza. Un arranque con el catálogo ampliado confirmó que las búsquedas
  de FSPX sin traducción bajaron de 109 a 78. [Contrato del traductor](docs/design.md)
- `ds_append` y `ds_consume` recuperaron otros 30 programas de cómputo. Los 227 de la muestra de 279 que ahora
  se traducen pasaron `spirv-val`. Vulkan devolvió los valores esperados en la RX 5500M con wave32, wave64 nativa y
  wave64 emulada. Un arranque con el catálogo nuevo registró 48 búsquedas FSPX sin traducción.
- El ensayo largo con ese catálogo llegó a 43.502 lecturas sin errores y al menos 22.380 presentaciones en
  20 min 18 s. La última captura seguía en la carga ilustrada. El usuario detuvo la prueba manualmente con
  `SIGKILL`. La traza no registró excepciones durante el ensayo.
- En otra prueba, el menú aceptó A, dio paso a la cinemática y después la ventana quedó negra. DirectStorage
  volvió a avanzar y completó 26.381 solicitudes sin errores. El juego terminó con un breakpoint a los 8 min 42 s.
  La comprobación que falló toma la VA de un recurso, la convierte a la vista CPU si pertenece a la ventana GPU
  y valida el rango resultante. Se corrigió `GetGPUVirtualAddress` para las texturas colocadas por el slot 133,
  que ahora devuelven la dirección de colocación al igual que en Mandy. La prueba sintética cubre la textura
  streameada y el camino con imagen Vulkan separada.
  [Ruta de recursos colocados](docs/d3d12_vulkan.md) · [Referencia Mandy](https://github.com/ProjectLeonida/mandy/commit/273b3bdf9d6e736442ad584ad464df6e86ee928b)
- Las primeras 64 copias de tablas de páginas encontraron respaldo para todas las fuentes solicitadas. El perfil
  tampoco registró operaciones en la lista de trabajo diferido por fences durante esa corrida. El slot 74 del
  dispositivo es `RegisterPagePoolX`, según la cabecera Scarlett. Aún queda implementar el registro del pool.
- El binario corregido conservó las ilustraciones y superó el punto del breakpoint. Alcanzó 37.490 solicitudes
  de DirectStorage sin errores y al menos 8.580 presentaciones antes de que se detuviera manualmente. Vulkan
  devolvió la imagen de carga a color en la lectura del cuadro 8.000. Faltó verificar un cuadro del mundo.
  [Relevo de trabajo](prompt.md)
- En la RX 5500M, `ms_wave_info_s3` pasó de negro a 4.096 píxeles correctos al publicar el conteo de
  primitivas desde la wave que ejecuta `MSG_GS_ALLOC_REQ`. Pasaron cinco pruebas GPU de mesh como compute. La
  sexta requiere la extensión de coordenadas baricéntricas, ausente en este equipo. Una muestra de 100 shaders
  mesh se tradujo y pasó `spirv-val` antes y después. Sigue pendiente conectar mesh como compute al runtime
  del juego. [Contrato del traductor](docs/design.md)

## GDKX y muestras para reproducir el comportamiento de Xbox

- **XMem.** `xmem.h` de GDKX 261000 confirma el retorno `BOOL` y el resultado de 64 bytes de `XMemVirtualQuery`,
  así como el contador de puntero de `XMemMapPhysicalPagesScatter`. El shim ya usa esas firmas y `xmem_test` pasó
  con Wine. `System/MemoryPlaceholders` muestra cómo se reservan y reutilizan los rangos para gráficos.
- **Texturas.** `Graphics/FastBlockCompress` comparte una dirección entre una textura BC3 o BC5 y una textura UAV
  de enteros de 128 bits por bloque. Para los mips de 2×2 y 1×1, coloca vistas lineales en los offsets que calcula XG.
  JueVI crea una imagen Vulkan aparte para esos recursos de escritura. Hace falta confirmar con una traza si el
  juego escribe y muestrea ese par de alias durante la transición. [FastBlockCompress](https://learn.microsoft.com/en-us/samples/microsoft/xbox-gdk-samples/fastblockcompress/)
- **Cargas y sincronización.** `Graphics/DirectStorageTextureShuffling` encadena lectura y descompresión, una fence,
  un despacho de cómputo y una espera en la cola gráfica. `System/SimpleDirectStorageCombo` muestra la semántica de
  `EnqueueStatus`, cancelación y colas múltiples. Estos ejemplos permiten construir pruebas pequeñas de esas esperas.
- **Audio, entrada y tareas.** `Audio/SimplePlaySoundStream` comprueba `BuffersQueued` y libera cada búfer al recibir
  `OnBufferEnd`. `System/GameInputSequential` consume lecturas con `GetNextReading`.
  `System/AsynchronousProgramming` muestra puertos de trabajo y finalización manuales o gestionados por hilos.
- **Herramientas.** `Tools/DiaStreamPdbParse` resuelve pilas con PDB. `Tools/QueryingTimingCapture` consulta las
  esperas y cambios de contexto de capturas PIX. `Tools/xbdepends` clasifica dependencias de ejecutables y DLL.
  `Tools/xtexconv` prepara texturas tiled y `Graphics/MeshletCull` muestra el payload entre shaders de amplificación
  y de mesh.

## Revisión de MegaFork y xcl amd-dev

- **Mandy `493867366`.** El resumen de pipelines identifica compilaciones sin final registrado y mide cuánto espera
  una lista al usar un pipeline. Es un modelo para añadir mediciones al runtime de JueVI. El pull también incluye
  una prueba corregida de dispatch con heap de descriptores y un ajuste de GameInput al arrastrar la ventana.
- **Trabajo de Mandy en revisión.** El PR #2541 mueve la reproducción de listas retenidas al hilo de su propia cola.
  En JueVI `VulkanQueue::release_ready()` también se ejecuta en el hilo que emite la señal. El PR #2549 mide cuánta
  memoria reclaman por duplicado las texturas colocadas en direcciones solapadas, incluido el patrón de
  `FastBlockCompress`. El PR #2506 extiende la serialización de waves al traductor de mesh como compute y #2492
  acerca el despacho indirecto de mesh al directo. El PR #2566 integra cambios mayores de colas, memoria y des-tileado
  que se pueden contrastar por separado. [Colas #2541](https://github.com/ProjectLeonida/mandy/pull/2541) · [Texturas #2549](https://github.com/ProjectLeonida/mandy/pull/2549) · [Mesh #2506](https://github.com/ProjectLeonida/mandy/pull/2506) · [Indirecto #2492](https://github.com/ProjectLeonida/mandy/pull/2492) · [Integración #2566](https://github.com/ProjectLeonida/mandy/pull/2566)

- **DirectStorage.** Leonida ya tenía handles independientes para los lectores. Extendí su lectura anticipada a archivos comprimidos con zlib y BCPack. El worker de la cola conserva el orden de descompresión, escritura y notificación. Con 12 lectores pasaron 514 comprobaciones, incluida una tanda mixta que verifica el primer HRESULT de fallo y las escrituras sobre un mismo destino. Con un solo lector volvieron a aparecer los dos fallos de páginas de guarda bajo Wine que ya registraba `goal.md`. El nuevo binario usa el decodificador del checkout NVIDIA MegaFork, cuyos archivos coinciden con los de la copia local de Belobug. La partida volvió a mostrar las tarjetas a color y superó las 27.000 solicitudes sin errores de DirectStorage antes de detener la prueba a petición del usuario. [DirectStorage](docs/directstorage.md) · [Lectura de archivos en MegaFork](https://github.com/rorodev6/victory-nvidia-megafork/commit/fbc1830)
- **Transición al mundo.** MegaFork corrigió un envío anticipado que podía leer una lista de páginas antes de que el juego la llenara. Las colas del juego observadas en Leonida tienen el envío automático desactivado. Conviene centrar el diagnóstico de esa pasada en qué señal, pipeline o transferencia espera el motor después de `Submit`. Los 275 fallos de compute del slot 67 coinciden con programas FSPX disponibles localmente que carecen de un módulo en el índice SPIR-V. El recuento confirma que los programas están en la biblioteca de entrada. Falta clasificar por qué se rechazó su traducción. [Orden de envío en MegaFork](https://github.com/rorodev6/victory-nvidia-megafork/commit/68e10e5) · [Búsqueda de programas en el runtime](docs/fspx.md)
- **xcl `amd-dev` (`7c795f5e`).** Su traza de carga registra señales, esperas y trabajo pendiente por cola, con perfil de CPU y GPU. Es la referencia más directa para localizar la espera en Leonida. Para las texturas, sirven el reciclaje de staging por fences de cada cola y el reintento de subidas cuyo staging sigue ocupado. El ajuste del traductor de xcl para bucles compute apunta a LLPC en su ruta DXIL y requeriría evidencia equivalente antes de aplicarlo a SPIR-V. [Diagnóstico de la carga](https://github.com/xcl-dev/xcl/commit/71b8e6e0) · [Reciclaje de staging](https://github.com/xcl-dev/xcl/commit/706d0ce0) · [Reintentos de subida](https://github.com/xcl-dev/xcl/commit/16b94371)
- **Geometría para RDNA1.** Las referencias probadas siguen usando mesh shaders para dibujar el mundo. xcl separa el programa NGG de Xbox en una pasada compute y una pasada mesh. El trabajo local de Antigravity en `swarm-mesh-compute-2-106fc652` ya tiene cambios para leer los metadatos, generar el shader de vértices y procesar el dibujo en el replay de Vulkan. En el diff revisado todavía faltaba conectar la creación del PSO en `d3d12_vulkan_device.cpp`. El criterio es probar primero `DispatchMesh` directo en la RX 5500M y luego la variante indirecta y los shaders de amplificación que pide el juego. [Requisitos de xcl](https://github.com/xcl-dev/xcl/tree/amd-dev#requirements) · [Contrato de mesh como compute](docs/design.md)
- **Otras referencias.** VIctory es la base de los shims. Belobug y VIctory-7900XTX aportan el orden de copias, la sincronización de texturas y la reducción de esperas al leer constantes preparadas por la GPU. VItoriaBr documenta barreras de buffers indirectos y casos límite de LDS y de wave32 que sirven para contrastar los rechazos del traductor. GitHub devolvió 404 sin credenciales para Belobug y confirmó que MegaFork NVIDIA y AMD son públicos. MegaFork NVIDIA documenta el prólogo jugable en RTX 5070 y conserva el requisito de mesh shaders. [MegaFork NVIDIA](https://github.com/rorodev6/victory-nvidia-megafork) · [MegaFork AMD](https://github.com/rorodev6/victory-megafork-amd) · [Orden de copias de VIctory-7900XTX](https://github.com/avatarmanz/VIctory-7900XTX/commit/84917c3) · [VItoriaBr](https://github.com/uiliannn/VItoriaBr)

## Arranque hasta el menú

Medí desde el lanzamiento de `gta6rt` hasta que el menú aceptó A y empezó el audio de la transición. Usé Wine con red aislada, un prefijo nuevo por corrida y una copia del perfil guardado. El paquete y la biblioteca SPIR-V estaban en el mismo HDD. [Configuración de arranque](docs/boot.md)

| Binario y condiciones | Primer cuadro | Menú visible | Respuesta a A |
| --- | ---: | ---: | ---: |
| Antes del cambio | 16,87 s | 148,29 s | 148,64 s |
| Lecturas grandes de SPIR-V | 16,86 s | 140,85 s | 141,20 s |
| Lectura y compilación diferidas | 16,87 s | 45,61 s | 45,96 s |
| Lectura y compilación diferidas con caché de Mesa desactivada | 16,06 s | 34,54 s | 34,88 s |
| Lectura y compilación diferidas con traza de DirectStorage por solicitud | 16,87 s | 35,28 s | 35,63 s |

La fase lenta del arranque leía módulos SPIR-V para PSO que todavía no se usaban. La lectura por bloques grandes reduce las llamadas de E/S. Con `LEONIDA_LAZY_PSO=1`, Vulkan carga los módulos compute y los gráficos ordinarios al primer uso. Los PSO que necesitan reescribir SPIR-V o generar un shader de geometría preparan sus módulos al crearse. Pasaron las pruebas de biblioteca, DirectStorage, validación de PSO, dibujo y compute. Dibujo y compute se verificaron con la opción diferida activa.

En los controles previos al cambio, una corrida con prefijo reutilizado quedó esperando antes del primer cuadro y otra terminó por una excepción en DirectStorage con la traza por solicitud activa. Las mediciones del menú son de corridas completas. La caché de páginas del sistema operativo siguió disponible durante las pruebas.
