# Estado de Leonida

Actualizado el 27 de noviembre de 2026. Rama `exp/ladder-frame-wine`, Vulkan nativo bajo Wine en una Radeon RX 5500M. [goal.md](goal.md) conserva el contexto de la configuración inicial y la pantalla de condiciones.

## Qué funciona

- Con un perfil guardado, Leonida pasa del menú a la cinemática inicial y llega a la **pantalla de carga con personajes y fondos a color**. El fallo del recuadro oscuro quedó aislado a los atlas BC7. El shader recibía descriptores válidos, pero sus imágenes apuntaban a una reserva exclusiva de GPU, mientras que los datos estaban en la reserva CPU correspondiente.
- Adapté el emparejamiento de reservas de xcl y la actualización de texturas antes de dibujar que usa VIctory. XMem marca los cambios de sus páginas de 64 KiB. Cuando un mip está completo, el backend lee la vista correspondiente, reordena los bloques y sube los datos a Vulkan. La prueba sintética comprobó ambas vistas y leyó de vuelta los píxeles exactos. [Ruta de texturas en Vulkan](docs/d3d12_vulkan.md)
- DirectStorage escribe a través de las páginas físicas de XMem. El build de prueba integró el decodificador BCPack de VIctory-Belobug-AMD mediante `LEONIDA_BCPACK_REFERENCE_SOURCE_DIR`. Actualicé con `git pull --ff-only` las cinco referencias locales de `~/Github/refs/`, incluidas xcl y VIctory-Belobug-AMD. [DirectStorage y BCPack](docs/directstorage.md)

## Qué se verificó

- La prueba en vivo usó un perfil temporal con la configuración ya guardada y Wine en una red aislada. Mostró las ilustraciones de carga y completó **52.279 solicitudes de DirectStorage con cero errores**. Al vencer el límite de 430 segundos, el juego seguía cargando datos. La entrada al mundo queda por verificar.
- Pasaron `dstorage_test` (507 comprobaciones), `xmem_test` (213), `xg_xs_test` (28) y `d3d12_draw_test` en la RX 5500M. El último ajuste evita consultar la reserva GPU de los mips que ya se subieron. Pasó la prueba sintética de Vulkan y queda por medir en otra ejecución del juego.
- El overlay de la prueba contiene la copia preparada de `ttdb_graphics.ttpf` y dos contenedores VFX con cuatro bloques zlib convertidos a formato en bruto. La ruta local es `/tmp/leonida-mirror-live.h4ut6uyp/overlay`. El auxiliar de VFX está en `/tmp/leonida-streamed-live.v1118e/vfx-overlay.py`. El overlay, las capturas y las trazas son temporales y se guardan fuera del repositorio. [Guía de arranque](docs/boot.md)

## Qué falta para jugar

1. **Aislar la transición al mundo.** Repetir con el binario final, el mismo overlay y un perfil temporal. Registrar en qué momento cesan las lecturas y qué operación, cola o señal queda pendiente. La última ejecución terminó por tiempo mientras DirectStorage seguía avanzando, así que la causa de la espera todavía está abierta. La prueba usó `LEONIDA_SKIP_INT3=1` como diagnóstico. Hace falta reproducir el recorrido sin depender de ese ajuste para darlo por estable.
2. **Completar los pipelines 3D.** En la RX 5500M falta `VK_EXT_mesh_shader` y el backend devuelve `E_NOTIMPL` para los PSO de mesh y las variantes con shaders de amplificación que el juego solicita. En esa misma pasada quedaron 275 fallos de creación de PSO de compute en el slot 67 por shaders sin traducir. Hay que identificar cuáles intervienen en la transición y completar la ruta de geometría para RDNA1. `--mesh-compute` cubre la traducción y tiene un banco de pruebas. Falta conectar su salida al dibujo en el runtime. [Contrato del traductor](docs/design.md) · [Banco de pruebas de mesh como compute](runtime/test/vk_harness.cpp)
3. **Verificar que se puede jugar y medir el rendimiento.** El criterio es entrar al mundo, ver geometría y personajes 3D y mover al jugador. Durante la carga, algunos lotes tardaron cientos de milisegundos en la preparación del lado CPU. Cuando el recorrido sea repetible, medir el tiempo por cuadro frente al objetivo de 60 FPS estables. Revisar también los cortes de audio que el usuario observó en la cinemática inicial.
