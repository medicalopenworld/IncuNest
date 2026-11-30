// Leccion 0 de ambos cursos: introduccion a la interfaz. Es el recorrido
// pasivo que antes vivia en HelpTour.cpp, ahora como tabla de pasos EXPLAIN.
#include "ui/training/lessons.h"

#include "ui.h"

// Textos ASCII sin acentos (las fuentes compiladas no tienen esos glifos).
static constexpr Step INTRO_STEPS[] = {
    EXPLAIN(nullptr, &ui_ScreenMain,
            "Bienvenido al tutorial de IncuNest. Te mostraremos cada control de "
            "la pantalla paso a paso. Pulsa SIGUIENTE para avanzar o SALIR en "
            "cualquier momento. Durante el recorrido no se acciona nada.",
            "Welcome to the IncuNest tutorial. We will show you each control on "
            "the screen step by step. Press NEXT to move on or EXIT at any time. "
            "Nothing is operated during the tour.",
            "Bienvenue dans le tutoriel IncuNest. Nous allons vous montrer chaque "
            "commande de l'ecran pas a pas. Appuyez sur SUIVANT pour avancer ou "
            "QUITTER a tout moment. Rien n'est actionne pendant la visite.",
            "Bem-vindo ao tutorial da IncuNest. Vamos mostrar cada comando do "
            "ecra passo a passo. Toca em SEGUINTE para avancar ou SAIR a "
            "qualquer momento. Durante o percurso nada e acionado."),
    EXPLAIN(&ui_ClockCont, &ui_ScreenMain,
            "Hora y fecha del equipo. Se ajustan a mano en MENU > FECHA Y "
            "HORA: de ellas dependen las marcas de tiempo del historial "
            "clinico.",
            "Device time and date. They are set manually in MENU > DATE AND "
            "TIME: the clinical history timestamps depend on them.",
            "Heure et date de l'appareil. Elles se reglent a la main dans MENU "
            "> DATE ET HEURE : les horodatages de l'historique clinique en "
            "dependent.",
            "Hora e data do equipamento. Acertam-se a mao em MENU > DATA E "
            "HORA: delas dependem as marcas de tempo do historico clinico."),
    EXPLAIN(&ui_ConnCont, &ui_ScreenMain,
            "Indicador de conectividad: WIFI o 2G y las barras de cobertura con "
            "el servidor de monitorizacion. Si se pierde el enlace con la placa "
            "de control, sale una X gris y parpadea SIN ENLACE.",
            "Connectivity indicator: WIFI or 2G and the signal bars to the "
            "monitoring server. If the link with the control board is lost, a "
            "grey X shows and LINK LOST blinks.",
            "Indicateur de connectivite : WIFI ou 2G et les barres de "
            "couverture vers le serveur de suivi. Si la liaison avec la carte "
            "de controle est perdue, une X grise s'affiche et HORS LIGNE "
            "clignote.",
            "Indicador de conectividade: WIFI ou 2G e as barras de cobertura "
            "com o servidor de monitorizacao. Se o elo com a placa de controlo "
            "se perder, aparece um X cinzento e pisca SEM LIGACAO."),
    EXPLAIN(&ui_ImgButton1, &ui_ScreenMain,
            "Candado. Un toque bloquea la pantalla para evitar toques "
            "accidentales. Tras 20 segundos sin tocar se bloquea sola; el "
            "anillo muestra el tiempo que falta.",
            "Padlock. One tap locks the screen to avoid accidental touches. "
            "After 20 seconds without touching it locks by itself; the ring "
            "shows the time left.",
            "Cadenas. Un appui verrouille l'ecran pour eviter les touches "
            "accidentelles. Apres 20 secondes sans contact il se verrouille "
            "seul ; l'anneau montre le temps restant.",
            "Fecho. Um toque bloqueia o ecra para evitar toques acidentais. "
            "Apos 20 segundos sem toque bloqueia sozinho; o anel mostra o "
            "tempo que falta."),
    EXPLAIN(&ui_HeadingPatientCont, &ui_ScreenMain,
            "Bebe al mando: nombre y edad del bebe en tratamiento. Solo "
            "aparece mientras hay alguna terapia en marcha.",
            "Baby in charge: name and age of the baby under treatment. It only "
            "appears while some therapy is running.",
            "Bebe en cours : nom et age du bebe traite. Il n'apparait que "
            "pendant une therapie en cours.",
            "Bebe em tratamento: nome e idade do bebe. So aparece enquanto "
            "houver alguma terapia em curso."),
    EXPLAIN(&ui_AlarmButton, &ui_ScreenMain,
            "Alarmas: lista de las alarmas activas con la accion recomendada, y "
            "registro de las pasadas. El numero rojo de su esquina indica "
            "cuantas hay activas. Los cuadrados azules del heading son los "
            "botones que se pueden tocar.",
            "Alarms: list of active alarms with the recommended action, and "
            "log of past ones. The red number in its corner shows how many "
            "are active. The blue squares in the heading are the buttons you "
            "can touch.",
            "Alarmes : liste des alarmes actives avec l'action recommandee, et "
            "journal des precedentes. Le chiffre rouge dans son coin indique "
            "combien sont actives. Les carres bleus de l'en-tete sont les "
            "boutons que l'on peut toucher.",
            "Alarmes: lista das alarmes ativas com a acao recomendada, e "
            "registo das passadas. O numero vermelho no seu canto indica "
            "quantas estao ativas. Os quadrados azuis do cabecalho sao os "
            "botoes que se podem tocar."),
    EXPLAIN(&ui_CheckImgMain, &ui_ScreenMain,
            "Este check verde significa que no hay ninguna alarma activa. "
            "Tocarlo abre el mismo centro de alarmas, con el registro de las "
            "pasadas abajo.",
            "This green check mark means there is no active alarm. Tapping it "
            "opens the same alarm center, with the log of past ones at the "
            "bottom.",
            "Cette coche verte signifie qu'aucune alarme n'est active. La "
            "toucher ouvre le meme centre d'alarmes, avec le journal des "
            "precedentes en bas.",
            "Este visto verde significa que nao ha nenhuma alarme ativa. "
            "Toca-lo abre o mesmo centro de alarmes, com o registo das "
            "passadas em baixo."),
    EXPLAIN(&ui_TempCont, &ui_ScreenMain,
            "Control de temperatura. Elige AIRE (cabina) o PIEL (sonda en el "
            "bebe). Las flechas ajustan la consigna; la cifra de la izquierda "
            "es la medida actual y la de la derecha, la consigna.",
            "Temperature control. Choose AIR (cabin) or SKIN (probe on the "
            "baby). The arrows adjust the setpoint; the left figure is the "
            "current reading and the right one, the setpoint.",
            "Controle de temperature. Choisissez AIR (habitacle) ou PEAU "
            "(sonde sur le bebe). Les fleches reglent la consigne ; le chiffre "
            "de gauche est la mesure actuelle et celui de droite, la "
            "consigne.",
            "Controlo de temperatura. Escolhe AR (cabina) ou PELE (sonda no "
            "bebe). As setas ajustam o valor definido; o numero da esquerda e "
            "a medida atual e o da direita, o valor definido."),
    EXPLAIN(&ui_TempToggleBtn, &ui_ScreenMain,
            "Con este boton activas o desactivas el control de temperatura. Al "
            "activarlo se te pediran los datos del bebe si aun no estan.",
            "This button turns temperature control on or off. When turning it "
            "on you will be asked for the baby data if not yet entered.",
            "Ce bouton active ou desactive le controle de temperature. A "
            "l'activation, les donnees du bebe vous seront demandees si elles "
            "manquent.",
            "Com este botao ativas ou desativas o controlo de temperatura. Ao "
            "ativar serao pedidos os dados do bebe se ainda nao existirem."),
    EXPLAIN(&ui_HumCont, &ui_ScreenMain,
            "Control de humedad: la consigna con las flechas y el boton "
            "inferior para activarlo. Se puede ocultar desde Ajustes > Modos.",
            "Humidity control: setpoint with the arrows and the lower button "
            "to turn it on. It can be hidden from Settings > Modes.",
            "Controle d'humidite : la consigne avec les fleches et le bouton "
            "du bas pour l'activer. Il peut etre masque depuis Parametres > "
            "Modes.",
            "Controlo de humidade: o valor definido com as setas e o botao "
            "inferior para o ativar. Pode ser escondido em Definicoes > Modos."),
    EXPLAIN(&ui_PhotoCont, &ui_ScreenMain,
            "Fototerapia: fija la duracion con + y - (20 minutos cada toque) y "
            "EMPEZAR arranca la cuenta atras. Cubre siempre los ojos del bebe "
            "antes de encender la luz.",
            "Phototherapy: set the duration with + and - (20 minutes per "
            "touch), START begins the countdown. Always cover the baby's eyes "
            "before switching the light on.",
            "Phototherapie : reglez la duree avec + et - (20 minutes par "
            "appui), DEMARRER lance le compte a rebours. Couvrez toujours les "
            "yeux du bebe avant d'allumer.",
            "Fototerapia: define a duracao com + e - (20 minutos por toque) e "
            "INICIAR arranca a contagem decrescente. Cobre sempre os olhos do "
            "bebe antes de acender a luz."),
    EXPLAIN(&ui_MenuButton, &ui_ScreenMain,
            "Menu: FECHA Y HORA; BEBES REGISTRADOS (BEBE NUEVO, altas, "
            "historial y curva de peso); AJUSTES (INFO del equipo, WiFi, "
            "idioma y modos); y AYUDA (estos cursos, video tutorial y "
            "soporte). Vamos a ver los ajustes.",
            "Menu: DATE AND TIME; REGISTERED BABIES (NEW BABY, discharges, "
            "history and weight curve); SETTINGS (device INFO, WiFi, language "
            "and modes); and HELP (these courses, video tutorial and "
            "support). Let's look at the settings.",
            "Menu : DATE ET HEURE ; BEBES ENREGISTRES (NOUVEAU BEBE, sorties, "
            "historique et courbe de poids) ; PARAMETRES (INFO, WiFi, langue "
            "et modes) ; et AIDE (ces cours, tutoriel video et support). "
            "Allons voir les parametres.",
            "Menu: DATA E HORA; BEBES REGISTADOS (BEBE NOVO, altas, historico "
            "e curva de peso); DEFINICOES (INFO, WiFi, idioma e modos); e "
            "AJUDA (estes cursos, video tutorial e suporte). Vamos ver as "
            "definicoes."),
    EXPLAIN(&ui_InfoCont, &ui_ScreenSettings,
            "INFO: numero de serie y versiones de firmware de la pantalla y de "
            "la placa. Tenlo a mano al contactar con soporte.",
            "INFO: serial number and firmware versions of the display and the "
            "board. Keep it handy when contacting support.",
            "INFO : numero de serie et versions du firmware de l'ecran et de "
            "la carte. Gardez-les a portee de main pour contacter le support.",
            "INFO: numero de serie e versoes de firmware do ecra e da placa. "
            "Tem-no a mao ao contactar o suporte."),
    EXPLAIN(&ui_WifiCont, &ui_ScreenSettings,
            "WiFi: red y contrasena para conectar el equipo al servidor de "
            "monitorizacion y recibir actualizaciones de firmware.",
            "WiFi: network and password to connect the device to the "
            "monitoring server and receive firmware updates.",
            "WiFi : reseau et mot de passe pour connecter l'appareil au "
            "serveur de suivi et recevoir les mises a jour du firmware.",
            "WiFi: rede e palavra-passe para ligar o equipamento ao servidor "
            "de monitorizacao e receber atualizacoes de firmware."),
    EXPLAIN(&ui_LanguagesCont, &ui_ScreenSettings,
            "Idioma: espanol, ingles, frances o portugues. Se aplica al "
            "instante a toda la pantalla y a la placa de control.",
            "Language: Spanish, English, French or Portuguese. It applies at "
            "once to the whole screen and to the control board.",
            "Langue : espagnol, anglais, francais ou portugais. Elle "
            "s'applique aussitot a tout l'ecran et a la carte de controle.",
            "Idioma: espanhol, ingles, frances ou portugues. Aplica-se de "
            "imediato a todo o ecra e a placa de controlo."),
    EXPLAIN(&ui_ModesCont, &ui_ScreenSettings,
            "Modos: control por piel, modo oscuro y control de humedad. Lo que "
            "desactives aqui desaparece de la pantalla principal.",
            "Modes: skin control, dark mode and humidity control. Whatever you "
            "disable here disappears from the main screen.",
            "Modes : controle par la peau, mode sombre et controle d'humidite. "
            "Ce que vous desactivez ici disparait de l'ecran principal.",
            "Modos: controlo por pele, modo escuro e controlo de humidade. O "
            "que desativares aqui desaparece do ecra principal."),
    EXPLAIN(&ui_ImgButton2, &ui_ScreenSettings,
            "Con esta flecha vuelves a la pantalla principal.",
            "This arrow takes you back to the main screen.",
            "Cette fleche vous ramene a l'ecran principal.",
            "Com esta seta voltas ao ecra principal."),
    EXPLAIN(nullptr, &ui_ScreenMain,
            "Fin de la introduccion. Las siguientes lecciones son practicas: "
            "tocaras los controles reales con la incubadora en modo formacion.",
            "End of the introduction. The next lessons are hands-on: you will "
            "touch the real controls with the incubator in training mode.",
            "Fin de l'introduction. Les lecons suivantes sont pratiques : vous "
            "toucherez les vraies commandes, l'incubateur etant en mode "
            "formation.",
            "Fim da introducao. As licoes seguintes sao praticas: vais tocar "
            "nos comandos reais com a incubadora em modo formacao."),
};

LESSON_TABLE_IS_ASCII(INTRO_STEPS);

const Lesson LESSON_INTRO = {
    0,
    T4("Conoce la pantalla", "Meet the screen", "Decouvrir l'ecran",
                                                "Conhece o ecra"),
    INTRO_STEPS,
    (uint8_t)(sizeof(INTRO_STEPS) / sizeof(INTRO_STEPS[0])),
    0,
    nullptr,
};
