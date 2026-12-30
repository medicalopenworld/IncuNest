# Plan de desarrollo del software de IncuNest-DC

**Estado: borrador del 2026-12-27, sin revisar ni aprobar.** Describe cómo se está desarrollando DC de verdad, no cómo debería hacerse en un proyecto ideal: la primera utilidad de este documento es ver qué le falta al proceso actual para cumplir la IEC 62304. Lo que falta está en el apartado 10.

Responde al apartado 5.1 de la IEC 62304 (planificación del desarrollo). El texto completo de la norma no está disponible en el proyecto: los apartados se citan de memoria y hay que comprobarlos antes de una auditoría.

**Identificadores.** Desde el 2026-12-29 los identificadores de trazabilidad llevan siglas tomadas del nombre inglés y conservan su número: HAZ-nn es un peligro (*hazard*; antes P-nn), SWR-nn un requisito de seguridad del software (*software requirement*; antes RS-nn) y PRB-nnn un hallazgo (*problem report*; antes H-nnn). El historial de git, los PR ya fusionados y los documentos anteriores a esa fecha usan las siglas antiguas.

## 1. Alcance

- **Qué cubre.** El firmware de `Firmware_DC/`: la imagen de la placa base (`motherBoard/`), la de la pantalla (`Display_HMI/`) y el código compartido (`components/`), con sus pruebas (`host_tests/`) y herramientas (`tools/`).
- **Qué no cubre.** El firmware anterior (`Firmware/`), la herramienta de grabación de fábrica, el servidor, la electrónica y la mecánica. La biblioteca de pulsioximetría `incunest_afe4490` se desarrolla en otro repositorio y aquí entra como software de terceros.
- **Clase de seguridad.** Propuesta: clase C para todo el software, en [seguridad_software.md](seguridad_software.md). Con clase C aplican todas las actividades de la norma.

## 2. Modelo de desarrollo

Incremental, por bloques. Cada bloque es un cambio acotado (una función, un grupo de correcciones de seguridad, un documento) que sigue siempre el mismo camino:

1. Se parte de la rama de integración `incunest-dc`, recién traída.
2. Se escribe el cambio junto con sus pruebas de PC, en una rama propia.
3. Se pasan todas las pruebas de PC y se compilan las dos imágenes sin avisos.
4. Si el cambio toca el comportamiento del equipo, se prueba en el banco con las placas reales y se apunta qué se probó y qué no.
5. Se abre una petición de fusión hacia `incunest-dc`. La integración continua repite las comprobaciones del apartado 6.3.
6. Otra revisión, independiente de quien lo escribió, lee el cambio y deja sus hallazgos. Se corrigen o se apuntan.
7. El responsable del proyecto decide la fusión. Nadie más fusiona.

DC no pasa a la rama de desarrollo general del repositorio hasta estar terminado.

Cuando DC parte de un comportamiento del firmware anterior, el punto de partida es reproducirlo; cada diferencia querida se apunta con su motivo en [diferencias_ard_dc.md](diferencias_ard_dc.md).

## 3. Quién hace qué

| Papel | Qué hace |
| --- | --- |
| Responsable del proyecto | Decide el alcance, aprueba cada subida y cada fusión, está presente en las pruebas del banco que encienden una salida, y decide lo que cambia el comportamiento respecto al firmware anterior |
| Autor | Escribe el código, las pruebas y los documentos de cada bloque. En este proyecto el autor es un asistente de inteligencia artificial que trabaja bajo la dirección del responsable; así consta en cada commit |
| Revisor independiente | Revisa cada petición de fusión sin haber participado en escribirla. Hoy es otra sesión del asistente, sin el contexto de la primera |
| Autor del firmware anterior | Se le consultan las decisiones de diseño heredadas y los hallazgos |

Este reparto tiene una consecuencia que hay que resolver antes de una auditoría: la norma pide verificación con independencia suficiente y personas competentes que respondan de ella. Hoy la revisión independiente no la hace una persona (apartado 10).

## 4. Qué se entrega en cada fase

| Actividad (IEC 62304) | Entregable | Dónde | Estado |
| --- | --- | --- | --- |
| 5.1 Planificación | Este plan | `docs/plan_desarrollo_software.md` | Borrador |
| 5.2 Requisitos | Requisitos de seguridad SWR-01 a SWR-12 | [seguridad_software.md](seguridad_software.md) | Borrador |
| 5.2 Requisitos | Requisitos del resto del software, SWR-13 a SWR-97 | [especificacion_requisitos_software.md](especificacion_requisitos_software.md), deducida del código el 2026-12-30 | Borrador, sin revisar |
| 5.3 Arquitectura | Descripción de la arquitectura | [arquitectura_software.md](arquitectura_software.md) | Borrador |
| 5.4 Diseño detallado | Comentarios de cabecera de cada unidad y sus pruebas | El código | Sin documento |
| 5.5 Implementación y verificación de unidades | Código y pruebas de PC | `components/`, `host_tests/` | En marcha |
| 5.6 Integración y pruebas de integración | Listas de comprobaciones del banco | `docs/e1_*_lista_de_comprobaciones.md` | Parcial |
| 5.7 Pruebas del sistema | Prueba larga en una incubadora real | — | **Falta** |
| 5.8 Liberación | Registro de liberación | [liberacion_primera_version.md](liberacion_primera_version.md) | Borrador |
| 6 Mantenimiento | — | — | **Falta** |
| 7 Gestión de riesgos | Lista inicial de peligros; expediente de riesgos (ISO 14971) | [seguridad_software.md](seguridad_software.md) | Lista inicial; **falta el expediente** |
| 8 Gestión de la configuración | Apartado 7 de este plan; lista de software de terceros | [lista_soup.md](lista_soup.md) | Borrador |
| 9 Resolución de problemas | Registro de hallazgos | Apartado 8 de este plan | En marcha, fuera del repositorio |

## 5. Normas, métodos y herramientas

- **Lenguaje.** C++17 para el código propio; C donde lo pide ESP-IDF.
- **Plataforma.** Sólo ESP-IDF, en la versión fijada. Sin Arduino ni PlatformIO; la integración continua lo comprueba.
- **Reglas de código.** Lógica sin hardware en `components/`, con pruebas de PC; hardware sólo en `main/`. La lógica de control, alarmas, sensores y enlace no reserva memoria dinámica (comprobado con una búsqueda, no con una herramienta). Las pruebas de PC se compilan con `-Wall -Wextra`. Comentarios en inglés. No hay todavía una norma de codificación escrita ni un analizador estático (apartado 10).
- **Herramientas.** Compiladores, CMake, Ninja y el resto, con sus versiones, en el apartado 4 de [lista_soup.md](lista_soup.md).
- **Normas del producto que guían los requisitos.** IEC 60601-1, IEC 60601-1-8 (alarmas), IEC 60601-2-19 (incubadoras), IEC 60601-2-50 (fototerapia). Los requisitos de seguridad citan la cláusula de la que salen.

## 6. Verificación

### 6.1 Pruebas de unidad

Cada componente sin hardware tiene sus pruebas en `host_tests/`, que se compilan y se ejecutan en el PC. A fecha de este borrador son 113 ejecutables y pasan todos. Un cambio de lógica no se da por hecho sin su prueba.

Límites: no se mide la cobertura, y el código de `main/` (el que une la lógica con el hardware) no tiene pruebas de PC.

### 6.2 Pruebas en el banco

Con una placa base y una pantalla reales, alimentadas como en el equipo. Las placas llevan un servidor de pruebas que permite leer el estado, inyectar mensajes y simular fallos; una herramienta (`tools/bench.py`) automatiza lo repetible.

Reglas de seguridad del banco: no se enciende el calefactor, la lámpara ni el humidificador sin el responsable delante; no se repite la plena potencia sostenida del calefactor.

Lo que se ha probado y lo que no, requisito por requisito, está en [liberacion_primera_version.md](liberacion_primera_version.md).

### 6.3 Integración continua

En cada petición de fusión hacia la rama de integración:

- comprobación de que no hay Arduino ni PlatformIO;
- compilación y ejecución de todas las pruebas de PC;
- compilación de las dos imágenes con la versión fijada de ESP-IDF;
- comprobación de que la configuración por defecto es la que entra en vigor;
- comprobación de que las rutinas de interrupción están en memoria interna.

### 6.4 Revisión

Cada petición de fusión la revisa otra sesión sin el contexto de la primera, con acceso al código y a las pruebas. Su informe se guarda y sus hallazgos se corrigen antes de fusionar o se apuntan en el registro.

## 7. Gestión de la configuración

- **Repositorio.** Git. Todo lo que entra en una imagen está en el repositorio o fijado desde él: la versión de ESP-IDF y la de cada componente de terceros están en `idf_component.yml` y `dependencies.lock`, con su commit.
- **Ramas.** Una rama por bloque, con una petición de fusión hacia `incunest-dc`. No se reescribe la historia de una rama publicada.
- **Versiones.** Cada imagen lleva su número `mayor.menor.parche`. El número sube en la misma petición de fusión que cambia la imagen; la tabla del README dice qué trae cada versión. Límite conocido: el número no identifica el commit exacto.
- **Lo que no está en el repositorio, a propósito.** Las credenciales y la clave privada de firma de las imágenes. El repositorio es público.
- **Imágenes.** La de actualización de la placa base va firmada. La imagen de liberación se compila sin el servidor de pruebas. Las condiciones están en [liberacion_primera_version.md](liberacion_primera_version.md).
- **Software de terceros.** [lista_soup.md](lista_soup.md): qué es cada elemento, su versión, qué se le exige, y la revisión de sus fallos publicados.

## 8. Resolución de problemas

Todo problema que aparece (al escribir, al revisar, en el banco o leyendo documentación) se apunta como hallazgo con un identificador `PRB-nnn`, y lleva: qué pasa, la evidencia, dónde está, la propuesta y el estado. Los de seguridad se arreglan en el momento; los demás se priorizan.

El registro de hallazgos se lleva fuera del repositorio. En el repositorio sólo se cita el identificador; los hallazgos de seguridad de la información no se detallan en él porque es público.

Las diferencias de comportamiento con el firmware anterior no son problemas: tienen su propio registro, `DIF-nnn`, en [diferencias_ard_dc.md](diferencias_ard_dc.md).

## 9. Trazabilidad

Hoy existe en un sentido: de cada requisito de seguridad a los elementos que lo cumplen y a las pruebas que lo verifican (apartado 8 de [arquitectura_software.md](arquitectura_software.md)), y de cada peligro a sus requisitos ([seguridad_software.md](seguridad_software.md)). Desde el 2026-12-30 hay además una especificación de requisitos del resto del software ([especificacion_requisitos_software.md](especificacion_requisitos_software.md)), con la prueba de PC de cada uno; le falta la trazabilidad hacia los peligros, hacia las pruebas del banco y hacia el código.

## 10. Qué le falta al proceso

Por orden de importancia para poder defender una primera versión:

1. **Una persona que revise.** La verificación independiente no puede descansar sólo en sesiones de un asistente. Hace falta decidir quién revisa y firma, y con qué alcance.
2. **Expediente de riesgos (ISO 14971).** Sólo hay una lista inicial de peligros. Sin él no se puede cerrar la valoración de los fallos del software de terceros ni justificar la clase de seguridad.
3. **Requisitos funcionales revisados.** Hay un primer borrador ([especificacion_requisitos_software.md](especificacion_requisitos_software.md)), deducido del código: falta que lo revise una persona y que cuelgue de unos requisitos del sistema.
4. **Prueba del sistema** en una incubadora real, con un protocolo escrito antes.
5. **Plan de mantenimiento** (apartado 6 de la norma): cómo se reciben los problemas del campo, cómo se decide una corrección y cómo se sigue el software de terceros.
6. **Norma de codificación y análisis estático.** No hay ninguno de los dos.
7. **Medir la cobertura** de las pruebas de unidad.
8. **Identificar el commit** en la versión que anuncia cada imagen.
9. **El texto completo de la IEC 62304**, para comprobar los apartados citados.
10. **El registro de hallazgos**, hoy fuera del repositorio y en una herramienta que no guarda versiones como las pide la norma: decidir dónde vive.
