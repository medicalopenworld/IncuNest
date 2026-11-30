// Curso de Enfermeria (spec hmi-training-courses). Orden pedido por el
// usuario: E0 intro, E1 alta y seguimiento del bebe, E2 temperatura por aire,
// E3 piel y sonda (solo si el modo piel esta habilitado en Ajustes), E4
// humedad (solo si el control de humedad esta habilitado), E5 fototerapia, E6
// atender una alarma, E7 salida del bebe, E8 bloqueo, E10 hora, E11 soporte
// (E9 tendencia se retiro, ver NURSE_LESSONS).
//
// Todas las lecciones salvo la intro son LESSON_INTERACTIVE: aunque bloquear
// la pantalla o abrir la ayuda no cambie nada en la placa, el sandbox activo
// es lo unico que hace legitimo un paso "hacer" (design decision 2).
#include "ui/training/lessons.h"

#include "CommTask.h"
#include "UITask.h"
#include "main.h"
#include "state/training_mode.h"
#include "ui.h"
#include "ui/AlarmCenter.h"
#include "ui/BabyExitDialog.h"
#include "ui/BabyHistory.h"
#include "ui/BabyWizard.h"
#include "ui/HelpDialog.h"
#include "ui/MenuDialog.h"
#include "ui/TelemetryHistory.h"
#include "ui/TimeDialog.h"

extern ui_lang_t g_lang;

namespace {

// ---- Objetivos (se evaluan por estado en cada vuelta de UI) -------------------

UiControlSnapshot snap() {
  UiControlSnapshot s;
  UI_GetControlSnapshot(&s);
  return s;
}

bool visible(lv_obj_t *o) { return o && lv_obj_is_visible(o); }

// Disponibilidad de lecciones ligadas a opciones de Ajustes > Modos.
bool availSkin() { return snap().skinPanelEnabled; }
bool availHum() { return snap().humidityEnabled; }

// Temperatura y asistente
bool goalWizardOpen() { return BabyWizard_IsOpen(); }
bool goalTempOn() { return snap().switchTemp && !BabyWizard_IsOpen(); }
bool goalTempOff() { return !snap().switchTemp && !BabyWizard_IsOpen(); }
// Fases del asistente, para explicar cada pantalla mientras el alumno la
// tiene delante (pasos libres encadenados).
bool goalWizardAtWeight() { return BabyWizard_GetStep() == BW_WEIGHT; }
bool goalWizardAtAge() { return BabyWizard_GetStep() == BW_AGE; }
bool goalWizardAtSummary() { return BabyWizard_GetStep() == BW_SUMMARY; }

// Los objetivos "sube la consigna" aceptan tambien el tope del rango: si el
// equipo ya estaba al maximo, el paso no puede quedarse sin salida.
double s_airBase = 0.0;
void enterAirBase() { s_airBase = snap().airTempValue; }
bool goalAirUpTwo() {
  const double a = snap().airTempValue;
  return a >= s_airBase + 0.39 || a >= AIR_TEMP_MAX - 0.01;
}

// Piel. La sonda es real (la placa la detecta): sin sonda el paso de
// seleccionar PIEL se da por cumplido para que la leccion no se quede colgada.
bool probeOk() { return g_skinProbeState == SKIN_PROBE_VALID; }
bool goalSkinSelectedOrNoProbe() {
  return snap().selectedPanel == SKIN_PANEL_SELECTED || !probeOk();
}

// Humedad
bool goalHumOnOrWizard() { return snap().switchHum || BabyWizard_IsOpen(); }
bool goalHumOn() { return snap().switchHum && !BabyWizard_IsOpen(); }
bool goalHumOff() { return !snap().switchHum; }
int s_humBase = 0;
void enterHumBase() { s_humBase = snap().humValue; }
bool goalHumUp() {
  const int h = snap().humValue;
  return h >= s_humBase + 5 || h >= HUM_MAX;
}

// Fototerapia
bool goalPhotoOnOrDialog() {
  return hmi_msg.phototherapyMode == PHOTOTHERAPY_ON || BabyWizard_IsOpen() ||
         visible(ui_PhotoSafetyOverlay);
}
bool goalPhotoOn() {
  return hmi_msg.phototherapyMode == PHOTOTHERAPY_ON && !BabyWizard_IsOpen() &&
         !visible(ui_PhotoSafetyOverlay);
}
bool goalPhotoOff() { return hmi_msg.phototherapyMode == PHOTOTHERAPY_OFF; }

// Alarmas
bool goalAlarmCenterOpen() { return AlarmCenter_IsOpen(); }
bool goalAlarmCenterClosed() { return !AlarmCenter_IsOpen(); }

// Bebes. En formacion el registro desde Bebes crea un bebe de practicas
// virtual (TRAINING_NEW_BABY_SEQ) que la lista y el asistente ofrecen junto a
// ZOE; ningun camino crea un perfil real. El asistente rechaza BEBE NUEVO y
// SALTAR (BabyWizard::trainingRefuse), asi que el unico camino que enciende
// el control es seleccionar a uno de los dos y el seq activo es de practicas.
bool goalBabyHistoryOpen() { return BabyHistory_IsOpen(); }
bool goalBabyHistoryClosed() { return !BabyHistory_IsOpen(); }
bool goalNewBabyAtName() { return BabyHistory_GetStep() == BH_NEW_NAME; }
bool goalNewBabyAtSex() { return BabyHistory_GetStep() == BH_NEW_SEX; }
bool goalNewBabyAtGest() { return BabyHistory_GetStep() == BH_NEW_GEST; }
bool goalNewBabyAtWeight() { return BabyHistory_GetStep() == BH_NEW_WEIGHT; }
// Registro hecho y lista de vuelta (recargandose o ya pintada).
bool goalNewBabyRegistered() {
  return BabyHistory_LastRegisteredSeq() != 0 &&
         BabyHistory_GetStep() == BH_LIST;
}
bool goalTrainingBabyAdmitted() {
  return snap().switchTemp && !BabyWizard_IsOpen() &&
         Training_IsPracticeSeq(BabyWizard_GetActiveSeq());
}
// Salida: el dialogo se permite solo en este paso, y el objetivo es haberlo
// visto abierto y despues cerrado con el control apagado.
bool s_exitSeen = false;
void enterExitStep() {
  s_exitSeen = false;
  Training_SetExitDialogAllowed(true);
}
bool goalExitDone() {
  if (BabyExitDialog_IsOpen()) s_exitSeen = true;
  return s_exitSeen && !BabyExitDialog_IsOpen() && !snap().switchTemp;
}
// El dialogo de salida solo se abre si el control llevaba encendido 5 s
// (BabyExitDialog, kMinActiveForExitMs). Tras APLICAR se espera con la
// pantalla sombreada, sin poder tocar el boton, para que un apagado rapido no
// deje la leccion sin dialogo y sin salida.
uint32_t s_settleTick = 0;
void enterSettle() { s_settleTick = lv_tick_get(); }
bool goalSettled() { return lv_tick_elaps(s_settleTick) >= 6000; }

// Bloqueo. Por pantalla activa, nunca por la global `locked`: esa vale true en
// la principal casi siempre (unlock_timeout_cb la rearma 5 s despues de
// desbloquear) y false en cuanto aparece el pop-up de desbloqueo, asi que
// como objetivo daria los dos gestos por hechos sin hacerlos.
bool goalLocked() {
  return lv_scr_act() == ui_ScreenLock && !visible(ui_UnlockCont);
}
bool goalUnlockPopup() {
  return lv_scr_act() == ui_ScreenLock && visible(ui_UnlockCont);
}
bool goalUnlocked() { return lv_scr_act() == ui_ScreenMain; }

// Hora, soporte. (goalTrendOpen/Closed se fueron con la leccion 9.)
bool goalTimeOpen() { return TimeDialog_IsOpen(); }
bool goalTimeClosed() { return !TimeDialog_IsOpen(); }
bool goalHelpOpen() { return HelpDialog_IsOpen(); }
bool goalHelpClosed() { return !HelpDialog_IsOpen(); }
// Hora, ayuda y bebes se abren desde el menu del heading: primero el menu.
bool goalMenuOpen() { return MenuDialog_IsOpen(); }

// ---- E1: alta y seguimiento del bebe ------------------------------------------

const Quiz QUIZ_BABY = {
    {T4("Solo para mostrar el nombre en pantalla",
        "Only to show the name on screen",
        "Seulement pour afficher le nom a l'ecran",
        "So para mostrar o nome no ecra"),
     T4("Para proponer la temperatura de aire y registrar la estancia",
        "To propose the air temperature and record the stay",
        "Pour proposer la temperature d'air et enregistrer le sejour",
        "Para propor a temperatura do ar e registar a estadia"),
     T4("Para conectarse a la red WiFi", "To connect to the WiFi network",
        "Pour se connecter au reseau WiFi",
        "Para se ligar a rede WiFi")},
    1,
    T4("Con peso, semanas y edad el equipo calcula el rango de temperatura "
       "neutra y propone una consigna. Ademas cada bebe tiene su registro: "
       "pesos, horas de terapia, salidas.",
       "With weight, weeks and age the device computes the neutral "
       "temperature range and proposes a setpoint. Each baby also has a "
       "record: weights, therapy hours, exits.",
       "Avec poids, semaines et age, l'appareil calcule la plage de "
       "temperature neutre et propose une consigne. Chaque bebe a aussi son "
       "dossier : poids, heures de therapie, sorties.",
       "Com peso, semanas e idade o equipamento calcula o intervalo de "
       "temperatura neutra e propoe um valor. Alem disso cada bebe tem o "
       "seu registo: pesos, horas de terapia, saidas."),
};

constexpr Step BABY_STEPS[] = {
    EXPLAIN(&ui_MenuButton, &ui_ScreenMain,
            "Cada bebe tiene su registro: nombre, semanas, pesos, horas de "
            "terapia y salidas. Se crea al ingresar, desde MENU > BEBES "
            "REGISTRADOS con BEBE NUEVO; si no se hizo, el asistente lo pide "
            "al encender la primera terapia. En formacion nada se guarda de "
            "verdad.",
            "Each baby has a record: name, weeks, weights, therapy hours and "
            "exits. It is created on admission, from MENU > REGISTERED BABIES "
            "with NEW BABY; if not, the assistant asks for it when the first "
            "therapy is switched on. In training nothing is really saved.",
            "Chaque bebe a son dossier : nom, semaines, poids, heures de "
            "therapie et sorties. Il se cree a l'admission, depuis MENU > "
            "BEBES ENREGISTRES avec NOUVEAU BEBE ; sinon l'assistant le "
            "demande a la premiere therapie. En formation rien n'est vraiment "
            "enregistre.",
            "Cada bebe tem o seu registo: nome, semanas, pesos, horas de "
            "terapia e saidas. Cria-se na admissao, em MENU > BEBES "
            "REGISTADOS com BEBE NOVO; se nao, o assistente pede-o ao ligar a "
            "primeira terapia. Em formacao nada fica guardado a serio."),
    DO(&ui_MenuButton, &ui_ScreenMain, goalMenuOpen,
       "Toca el boton MENU (las tres rayas, arriba a la derecha).",
       "Touch the MENU button (the three lines, top right).",
       "Touchez le bouton MENU (les trois traits, en haut a droite).",
       "Toca no botao MENU (as tres riscas, em cima a direita)."),
    DO(&ui_MenuBabiesBtn, &ui_ScreenMain, goalBabyHistoryOpen,
       "Toca BEBES REGISTRADOS. Dentro veras los bebes activos, los ya dados "
       "de alta y el boton BEBE NUEVO para registrar un ingreso.",
       "Touch REGISTERED BABIES. Inside you see the active babies, the "
       "discharged ones and the NEW BABY button to register an admission.",
       "Touchez BEBES ENREGISTRES. Dedans : les bebes actifs, ceux sortis et "
       "le bouton NOUVEAU BEBE pour enregistrer une admission.",
       "Toca em BEBES REGISTADOS. La dentro ves os bebes ativos, os que ja "
       "tiveram alta e o botao BEBE NOVO para registar uma admissao."),
    FREE(&ui_ScreenMain, goalNewBabyAtName,
         "Toca BEBE NUEVO, bajo la lista de activos, para registrar un "
         "ingreso.",
         "Touch NEW BABY, below the active list, to register an admission.",
         "Touchez NOUVEAU BEBE, sous la liste des actifs, pour enregistrer "
         "une admission.",
         "Toca em BEBE NOVO, abaixo da lista de ativos, para registar uma "
         "admissao."),
    FREE(&ui_ScreenMain, goalNewBabyAtSex,
         "1/4 Nombre: escribe el nombre o las iniciales del bebe con el "
         "teclado y pulsa CONTINUAR. Es como aparecera en la lista y en el "
         "historial.",
         "1/4 Name: type the baby's name or initials on the keyboard and "
         "press CONTINUE. This is how it will appear in the list and the "
         "history.",
         "1/4 Nom : saisissez le nom ou les initiales du bebe au clavier et "
         "CONTINUER. C'est ainsi qu'il apparaitra dans la liste et "
         "l'historique.",
         "1/4 Nome: escreve o nome ou as iniciais do bebe no teclado e toca "
         "em CONTINUAR. E assim que aparecera na lista e no historico."),
    FREE(&ui_ScreenMain, goalNewBabyAtGest,
         "2/4 Sexo: toca NINO o NINA. Si no consta, NO CONSTA: el registro "
         "sigue igual.",
         "2/4 Sex: touch BOY or GIRL. If it is not recorded, NOT RECORDED: "
         "the registration goes on the same.",
         "2/4 Sexe : touchez GARCON ou FILLE. S'il n'est pas connu, NON "
         "RENSEIGNE : l'enregistrement continue.",
         "2/4 Sexo: toca em MENINO ou MENINA. Se nao consta, NAO REGISTADO: "
         "o registo continua igual."),
    FREE(&ui_ScreenMain, goalNewBabyAtWeight,
         "3/4 Semanas de gestacion al nacer (20 a 40): con ellas y el peso el "
         "equipo calcula cuanto calor necesita el bebe. CONTINUAR.",
         "3/4 Gestational weeks at birth (20 to 40): with them and the weight "
         "the device computes how much warmth the baby needs. CONTINUE.",
         "3/4 Semaines de gestation a la naissance (20 a 40) : avec le poids, "
         "l'appareil en deduit la chaleur dont le bebe a besoin. CONTINUER.",
         "3/4 Semanas de gestacao ao nascer (20 a 40): com elas e o peso o "
         "equipamento calcula quanto calor precisa o bebe. CONTINUAR."),
    FREE(&ui_ScreenMain, goalNewBabyRegistered,
         "4/4 Peso al ingreso en gramos y REGISTRAR; si aun no lo has pesado, "
         "SIN PESO. Los dos crean el registro: hasta aqui la X no deja "
         "rastro. El bebe aparece en Activos.",
         "4/4 Admission weight in grams and REGISTER; if not weighed yet, NO "
         "WEIGHT. Both create the record: until here the X leaves no trace. "
         "The baby appears under Active.",
         "4/4 Poids a l'admission en grammes et ENREGISTRER ; pas encore "
         "pese : SANS POIDS. Les deux creent le dossier ; jusqu'ici la X ne "
         "laisse aucune trace. Le bebe apparait dans Actifs.",
         "4/4 Peso na admissao em gramas e REGISTAR; se ainda nao o pesaste, "
         "SEM PESO. Os dois criam o registo: ate aqui o X nao deixa rasto. O "
         "bebe aparece em Ativos."),
    FREE(&ui_ScreenMain, goalBabyHistoryClosed,
         "Ahi esta el registro nuevo, con ALTA para cuando salga. Toca su "
         "tarjeta para ver la curva de peso y ATRAS. Cierra con la X para "
         "continuar.",
         "There is the new record, with DISCHARGE for when the baby leaves. "
         "Touch its card to see the weight curve and BACK. Close with the X "
         "to continue.",
         "Voici le nouveau dossier, avec SORTIE pour le depart. Touchez sa "
         "carte pour voir la courbe de poids et RETOUR. Fermez avec la X pour "
         "continuer.",
         "Ai esta o registo novo, com ALTA para quando sair. Toca no cartao "
         "para ver a curva de peso e VOLTAR. Fecha com o X para continuar."),
    DO(&ui_TempToggleBtn, &ui_ScreenMain, goalWizardOpen,
       "Al encender una terapia el equipo pregunta que bebe esta en la "
       "incubadora. Enciende el control de temperatura para abrir el "
       "asistente del bebe.",
       "When a therapy is switched on the device asks which baby is in the "
       "incubator. Turn temperature control on to open the baby assistant.",
       "En allumant une therapie, l'appareil demande quel bebe est dans "
       "l'incubateur. Allumez le controle de temperature pour ouvrir "
       "l'assistant bebe.",
       "Ao ligar uma terapia o equipamento pergunta que bebe esta na "
       "incubadora. Liga o controlo de temperatura para abrir o assistente "
       "do bebe."),
    FREE(&ui_ScreenMain, goalTrainingBabyAdmitted,
         "Selecciona al bebe que acabas de registrar. Introduce su peso de "
         "hoy en gramos y sus dias de vida: asi se registra un peso nuevo. "
         "Lee la temperatura propuesta y pulsa APLICAR. En formacion nada "
         "queda en el historial.",
         "Select the baby you have just registered. Enter today's weight in "
         "grams and the days of life: that is how a new weight is recorded. "
         "Read the proposed temperature and press APPLY. In training nothing "
         "stays in the history.",
         "Selectionnez le bebe que vous venez d'enregistrer. Saisissez son "
         "poids du jour en grammes et ses jours de vie : c'est ainsi qu'un "
         "poids s'enregistre. Lisez la temperature proposee et APPLIQUER. En "
         "formation rien ne reste dans l'historique.",
         "Seleciona o bebe que acabaste de registar. Introduz o peso de hoje "
         "em gramas e os dias de vida: assim regista-se um peso novo. Le a "
         "temperatura proposta e toca em APLICAR. Em formacao nada fica no "
         "historico."),
    EXPLAIN(&ui_MenuButton, &ui_ScreenMain,
            "Cada nuevo peso se registra desde el asistente y dibuja la curva "
            "de crecimiento en MENU > BEBES REGISTRADOS. Registra el peso a "
            "diario a la misma hora.",
            "Each new weight is recorded from the assistant and draws the "
            "growth curve in MENU > REGISTERED BABIES. Record the weight daily "
            "at the same time.",
            "Chaque nouveau poids s'enregistre depuis l'assistant et trace la "
            "courbe de croissance dans MENU > BEBES ENREGISTRES. Pesez chaque "
            "jour a la meme heure.",
            "Cada peso novo regista-se no assistente e desenha a curva de "
            "crescimento em MENU > BEBES REGISTADOS. Regista o peso todos os "
            "dias a mesma hora."),
    DO(&ui_TempToggleBtn, &ui_ScreenMain, goalTempOff,
       "Apaga el control de temperatura para terminar.",
       "Turn temperature control off to finish.",
       "Eteignez le controle de temperature pour terminer.",
       "Desliga o controlo de temperatura para terminar."),
    QUIZ(&ui_ScreenMain, &QUIZ_BABY,
         "Pregunta: para que pide el equipo los datos del bebe?",
         "Question: why does the device ask for the baby data?",
         "Question : pourquoi l'appareil demande-t-il les donnees du bebe ?",
         "Pergunta: para que pede o equipamento os dados do bebe?"),
};
LESSON_TABLE_IS_ASCII(BABY_STEPS);

// ---- E2: temperatura por aire ----------------------------------------------

const Quiz QUIZ_AIR = {
    {T4("La temperatura medida ahora en la cabina",
        "The temperature measured now in the cabin",
        "La temperature mesuree maintenant dans l'habitacle",
        "A temperatura medida agora na cabina"),
     T4("La consigna que has fijado", "The setpoint you have set",
        "La consigne que vous avez fixee",
        "O valor que definiste"),
     T4("La temperatura del bebe", "The baby's temperature",
        "La temperature du bebe",
        "A temperatura do bebe")},
    0,
    T4("La cifra de la izquierda es siempre la MEDIDA actual. La consigna es "
       "la de la derecha; la del bebe solo se ve en PIEL con la sonda "
       "puesta.",
       "The left figure is always the current READING. The setpoint is the "
       "right one; the baby's temperature is only shown in SKIN mode with "
       "the probe on.",
       "Le chiffre de gauche est toujours la MESURE actuelle. La consigne est "
       "celui de droite ; celle du bebe ne se voit qu'en PEAU avec la sonde.",
       "O numero da esquerda e sempre a MEDIDA atual. O valor definido e o "
       "da direita; o do bebe so se ve em PELE com a sonda colocada."),
};

constexpr Step AIR_STEPS[] = {
    EXPLAIN(&ui_TempCont, &ui_ScreenMain,
            "Vamos a encender el control de temperatura por aire. Estamos en "
            "modo formacion: la incubadora actua de verdad, pero el bebe ZOE "
            "es de practica y nada queda registrado.",
            "Let's turn on air temperature control. We are in training mode: "
            "the incubator really acts, but baby ZOE is a practice baby and "
            "nothing is recorded.",
            "Allumons le controle de temperature par air. Nous sommes en mode "
            "formation : l'incubateur agit vraiment, mais le bebe ZOE est un "
            "bebe d'exercice et rien n'est enregistre.",
            "Vamos ligar o controlo de temperatura por ar. Estamos em modo "
            "formacao: a incubadora atua a serio, mas a bebe ZOE e de pratica "
            "e nada fica registado."),
    DO(&ui_TempToggleBtn, &ui_ScreenMain, goalWizardOpen,
       "Toca el boton de encendido del control de temperatura. Se abrira el "
       "asistente del bebe: antes de calentar, el equipo necesita saber a "
       "quien esta cuidando.",
       "Touch the temperature control power button. The baby assistant will "
       "open: before heating, the device needs to know who it is caring for.",
       "Touchez le bouton de mise en marche du controle de temperature. "
       "L'assistant bebe s'ouvre : avant de chauffer, l'appareil doit savoir "
       "de qui il s'occupe.",
       "Toca no botao de ligar do controlo de temperatura. Abre-se o "
       "assistente do bebe: antes de aquecer, o equipamento precisa de "
       "saber de quem esta a cuidar."),
    // Un paso libre por pantalla del asistente: la explicacion se lee con la
    // pantalla delante y avanza cuando el alumno pasa a la siguiente.
    FREE(&ui_ScreenMain, goalWizardAtWeight,
         "1/4 Bebe: la lista muestra los bebes registrados. Selecciona a ZOE. "
         "Con un bebe real nuevo usarias BEBE NUEVO (nombre, sexo y semanas "
         "de gestacion).",
         "1/4 Baby: the list shows the registered babies. Select ZOE. With a "
         "real new baby you would use NEW BABY (name, sex and gestational "
         "weeks).",
         "1/4 Bebe : la liste montre les bebes enregistres. Selectionnez ZOE. "
         "Pour un vrai nouveau bebe : NOUVEAU BEBE (nom, sexe et semaines "
         "de gestation).",
         "1/4 Bebe: a lista mostra os bebes registados. Seleciona a ZOE. "
         "Com um bebe real novo usarias BEBE NOVO (nome, sexo e semanas de "
         "gestacao)."),
    FREE(&ui_ScreenMain, goalWizardAtAge,
         "2/4 Peso: introduce el peso de hoy en gramos. El peso y las semanas "
         "de gestacion definen cuanto calor necesita el bebe para no gastar "
         "energia en calentarse.",
         "2/4 Weight: enter today's weight in grams. Weight and gestational "
         "weeks define how much warmth the baby needs to avoid spending energy "
         "on keeping warm.",
         "2/4 Poids : saisissez le poids du jour en grammes. Poids et semaines "
         "de gestation definissent la chaleur dont le bebe a besoin pour ne "
         "pas depenser d'energie.",
         "2/4 Peso: introduz o peso de hoje em gramas. O peso e as semanas "
         "de gestacao definem quanto calor precisa o bebe para nao gastar "
         "energia a aquecer-se."),
    FREE(&ui_ScreenMain, goalWizardAtSummary,
         "3/4 Dias de vida: la temperatura neutra baja a medida que el bebe "
         "crece. Introduce los dias desde el nacimiento y pulsa CONTINUAR.",
         "3/4 Days of life: the neutral temperature falls as the baby grows. "
         "Enter the days since birth and press CONTINUE.",
         "3/4 Jours de vie : la temperature neutre baisse a mesure que le bebe "
         "grandit. Saisissez les jours depuis la naissance et CONTINUER.",
         "3/4 Dias de vida: a temperatura neutra baixa a medida que o bebe "
         "cresce. Introduz os dias desde o nascimento e toca em CONTINUAR."),
    FREE(&ui_ScreenMain, goalTempOn,
         "4/4 Resumen: con peso, semanas y dias el equipo calcula el rango de "
         "temperatura neutra y propone una consigna de aire. APLICAR la fija y "
         "enciende el control.",
         "4/4 Summary: with weight, weeks and days the device computes the "
         "neutral temperature range and proposes an air setpoint. APPLY sets "
         "it and turns the control on.",
         "4/4 Resume : avec poids, semaines et jours l'appareil calcule la "
         "plage de temperature neutre et propose une consigne d'air. APPLIQUER "
         "la fixe et allume le controle.",
         "4/4 Resumo: com peso, semanas e dias o equipamento calcula o "
         "intervalo de temperatura neutra e propoe um valor de ar. APLICAR "
         "fixa-o e liga o controlo."),
    EXPLAIN(&ui_AirPanel, &ui_ScreenMain,
            "El control ha quedado en AIRE con la consigna propuesta: regula "
            "por la temperatura de la cabina. PIEL usa la sonda sobre el bebe.",
            "Control is now in AIR with the proposed setpoint: it regulates on "
            "cabin temperature. SKIN uses the probe on the baby.",
            "Le controle est en AIR avec la consigne proposee : il regule sur "
            "la temperature de l'habitacle. PEAU utilise la sonde sur le bebe.",
            "O controlo ficou em AR com o valor proposto: regula pela "
            "temperatura da cabina. PELE usa a sonda sobre o bebe."),
    DO_ENTER(&ui_ImgArrowUpTemp, &ui_ScreenMain, goalAirUpTwo, enterAirBase,
             "Si el medico indica otra consigna, se ajusta con las flechas. "
             "Subela dos pasos (0,2 grados cada toque).",
             "If the doctor indicates another setpoint, adjust it with the "
             "arrows. Raise it two steps (0.2 degrees per touch).",
             "Si le medecin indique une autre consigne, reglez-la avec les "
             "fleches. Montez-la de deux pas (0,2 degre par appui).",
             "Se o medico indicar outro valor, ajusta-se com as setas. Sobe-o "
             "dois passos (0,2 graus por toque)."),
    EXPLAIN(&ui_AirPanel, &ui_ScreenMain,
            "La cifra de la izquierda es la temperatura medida ahora; la de la "
            "derecha es tu consigna. La incubadora calienta hasta igualarlas: "
            "fijate en la barra de potencia del calefactor.",
            "The left figure is the temperature measured now; the right one "
            "is your setpoint. The incubator heats until they match: watch "
            "the heater power bar.",
            "Le chiffre de gauche est la temperature mesuree ; celui de droite "
            "est votre consigne. L'incubateur chauffe jusqu'a les egaler : "
            "observez la barre de puissance du chauffage.",
            "O numero da esquerda e a temperatura medida agora; o da direita e "
            "o teu valor definido. A incubadora aquece ate iguala-los: repara "
            "na barra de potencia do aquecedor."),
    DO(&ui_TempToggleBtn, &ui_ScreenMain, goalTempOff,
       "Apaga el control de temperatura con el mismo boton.",
       "Turn temperature control off with the same button.",
       "Eteignez le controle de temperature avec le meme bouton.",
       "Desliga o controlo de temperatura com o mesmo botao."),
    QUIZ(&ui_ScreenMain, &QUIZ_AIR,
         "Pregunta: en el panel AIRE, la cifra de la izquierda es...",
         "Question: in the AIR panel, the left figure is...",
         "Question : dans le panneau AIR, le chiffre de gauche est...",
         "Pergunta: no painel AR, o numero da esquerda e..."),
};
LESSON_TABLE_IS_ASCII(AIR_STEPS);

// ---- E3: control por piel y sonda (solo con el modo piel habilitado) -----------

const Quiz QUIZ_SKIN = {
    {T4("Que el bebe tenga menos de 1500 g", "The baby weighing under 1500 g",
        "Que le bebe pese moins de 1500 g",
        "Que o bebe tenha menos de 1500 g"),
     T4("Que la sonda de piel este conectada y bien colocada",
        "The skin probe connected and well placed",
        "Que la sonde cutanee soit branchee et bien placee",
        "Que a sonda de pele esteja ligada e bem colocada"),
     T4("Que el control de humedad este activo", "Humidity control being on",
        "Que le controle d'humidite soit actif",
        "Que o controlo de humidade esteja ativo")},
    1,
    T4("El modo piel regula por la temperatura del bebe: sin sonda conectada "
       "el equipo lo rechaza y avisa. La consigna de piel es fija, 36,5 "
       "grados.",
       "Skin mode regulates on the baby's temperature: without a connected "
       "probe the device refuses it and warns. The skin setpoint is fixed at "
       "36.5 degrees.",
       "Le mode peau regule sur la temperature du bebe : sans sonde branchee "
       "l'appareil refuse et avertit. La consigne peau est fixe, 36,5 "
       "degres.",
       "O modo pele regula pela temperatura do bebe: sem sonda ligada o "
       "equipamento recusa-o e avisa. O valor de pele e fixo, 36,5 graus."),
};

constexpr Step SKIN_STEPS[] = {
    EXPLAIN(&ui_TempCont, &ui_ScreenMain,
            "El modo PIEL regula por la temperatura del bebe, medida con la "
            "sonda pegada a su piel. Esta habilitado en Ajustes > Modos; hace "
            "falta la sonda conectada.",
            "SKIN mode regulates on the baby's temperature, measured by the "
            "probe stuck to the skin. It is enabled in Settings > Modes; the "
            "probe must be connected.",
            "Le mode PEAU regule sur la temperature du bebe, mesuree par la "
            "sonde collee a la peau. Il est active dans Parametres > Modes ; la "
            "sonde doit etre branchee.",
            "O modo PELE regula pela temperatura do bebe, medida com a sonda "
            "colada a sua pele. Ativa-se em Definicoes > Modos; e precisa a "
            "sonda ligada."),
    DO(&ui_TempToggleBtn, &ui_ScreenMain, goalWizardOpen,
       "Enciende el control de temperatura.",
       "Turn temperature control on.",
       "Allumez le controle de temperature.",
       "Liga o controlo de temperatura."),
    FREE(&ui_ScreenMain, goalTempOn,
         "Selecciona a ZOE, introduce peso y dias de vida y pulsa APLICAR.",
         "Select ZOE, enter weight and days of life and press APPLY.",
         "Selectionnez ZOE, saisissez poids et jours de vie et APPLIQUER.",
         "Seleciona a ZOE, introduz peso e dias de vida e toca em APLICAR."),
    DO(&ui_SkinPanel, &ui_ScreenMain, goalSkinSelectedOrNoProbe,
       "Toca PIEL para regular por la temperatura del bebe. Sin sonda "
       "conectada este paso se salta.",
       "Touch SKIN to regulate on the baby's temperature. Without a connected "
       "probe this step is skipped.",
       "Touchez PEAU pour reguler sur la temperature du bebe. Sans sonde "
       "branchee cette etape est sautee.",
       "Toca em PELE para regular pela temperatura do bebe. Sem sonda "
       "ligada este passo salta-se."),
    EXPLAIN(&ui_SkinPanel, &ui_ScreenMain,
            "En PIEL la consigna es fija: 36,5 grados sobre la piel del bebe; "
            "las flechas no la cambian. Coloca la sonda en el abdomen, lejos "
            "del higado, y fijala con el adhesivo.",
            "In SKIN the setpoint is fixed: 36.5 degrees on the baby's skin; "
            "the arrows do not change it. Place the probe on the abdomen, away "
            "from the liver, and fix it with the adhesive.",
            "En PEAU la consigne est fixe : 36,5 degres sur la peau du bebe ; "
            "les fleches ne la changent pas. Placez la sonde sur l'abdomen, "
            "loin du foie, et fixez-la avec l'adhesif.",
            "Em PELE o valor e fixo: 36,5 graus sobre a pele do bebe; as setas "
            "nao o mudam. Coloca a sonda no abdomen, longe do figado, e fixa-a "
            "com o adesivo."),
    EXPLAIN(nullptr, &ui_ScreenMain,
            "Si la sonda se despega, el equipo avisa y pasa a proteger al "
            "bebe: revisa la sonda antes que nada. La temperatura de la "
            "cabina sigue visible en el panel AIRE.",
            "If the probe comes off, the device warns and protects the baby: "
            "check the probe first of all. Cabin temperature stays visible in "
            "the AIR panel.",
            "Si la sonde se decolle, l'appareil avertit et protege le bebe : "
            "verifiez la sonde avant tout. La temperature de l'habitacle "
            "reste visible dans le panneau AIR.",
            "Se a sonda se descolar, o equipamento avisa e passa a proteger o "
            "bebe: verifica a sonda antes de mais. A temperatura da cabina "
            "continua visivel no painel AR."),
    DO(&ui_TempToggleBtn, &ui_ScreenMain, goalTempOff,
       "Apaga el control de temperatura.",
       "Turn temperature control off.",
       "Eteignez le controle de temperature.",
       "Desliga o controlo de temperatura."),
    QUIZ(&ui_ScreenMain, &QUIZ_SKIN,
         "Pregunta: que hace falta para usar el modo PIEL?",
         "Question: what is needed to use SKIN mode?",
         "Question : que faut-il pour utiliser le mode PEAU ?",
         "Pergunta: o que e preciso para usar o modo PELE?"),
};
LESSON_TABLE_IS_ASCII(SKIN_STEPS);

// ---- E4: humedad (solo con el control de humedad habilitado) ---------------------

const Quiz QUIZ_HUM = {
    {T4("Sube la temperatura del aire", "It raises the air temperature",
        "Elle augmente la temperature de l'air",
        "Sobe a temperatura do ar"),
     T4("Reduce la perdida de agua y calor por la piel del bebe",
        "It reduces water and heat loss through the baby's skin",
        "Elle reduit la perte d'eau et de chaleur par la peau du bebe",
        "Reduz a perda de agua e calor pela pele do bebe"),
     T4("Limpia el aire de la cabina", "It cleans the cabin air",
        "Elle nettoie l'air de l'habitacle",
        "Limpa o ar da cabina")},
    1,
    T4("La humedad alta reduce la evaporacion por la piel, muy fina en "
       "prematuros, y con ella la perdida de agua y de calor. Se ajusta por "
       "peso y edad.",
       "High humidity reduces evaporation through the skin, very thin in "
       "preterm babies, and with it water and heat loss. It is set by weight "
       "and age.",
       "L'humidite elevee reduit l'evaporation par la peau, tres fine chez "
       "les prematures, et avec elle la perte d'eau et de chaleur. Elle se "
       "regle selon poids et age.",
       "A humidade alta reduz a evaporacao pela pele, muito fina nos "
       "prematuros, e com ela a perda de agua e de calor. Ajusta-se por "
       "peso e idade."),
};

constexpr Step HUM_STEPS[] = {
    EXPLAIN(&ui_HumCont, &ui_ScreenMain,
            "Control de humedad. La cifra de la izquierda es la humedad medida "
            "en la cabina; la de la derecha, tu consigna.",
            "Humidity control. The left figure is the humidity measured in the "
            "cabin; the right one, your setpoint.",
            "Controle d'humidite. Le chiffre de gauche est l'humidite "
            "mesuree ; celui de droite, votre consigne.",
            "Controlo de humidade. O numero da esquerda e a humidade medida na "
            "cabina; o da direita, o teu valor definido."),
    DO(&ui_HumToggleBtn, &ui_ScreenMain, goalHumOnOrWizard,
       "Toca el boton de encendido de la humedad. Se abrira el asistente "
       "para identificar al bebe.",
       "Touch the humidity power button. The assistant opens to identify the "
       "baby.",
       "Touchez le bouton de mise en marche de l'humidite. L'assistant "
       "s'ouvre pour identifier le bebe.",
       "Toca no botao de ligar da humidade. Abre-se o assistente para "
       "identificar o bebe."),
    FREE(&ui_ScreenMain, goalHumOn,
         "Selecciona a ZOE en la lista. Al terminar, la humedad queda "
         "encendida.",
         "Select ZOE in the list. When done, humidity is on.",
         "Selectionnez ZOE dans la liste. A la fin, l'humidite est allumee.",
         "Seleciona a ZOE na lista. Ao terminar, a humidade fica ligada."),
    // La imagen y no su fondo: el callback vive en ui_ImgArrowUpHum (igual
    // que ui_ImgArrowUpTemp en E2), y el hueco del fondo con su area extendida
    // dejaba pasar toques que no hacian nada.
    DO_ENTER(&ui_ImgArrowUpHum, &ui_ScreenMain, goalHumUp, enterHumBase,
             "Sube la consigna de humedad un paso con la flecha (5 % cada "
             "toque).",
             "Raise the humidity setpoint one step with the arrow (5% per "
             "touch).",
             "Montez la consigne d'humidite d'un pas avec la fleche (5 % par "
             "appui).",
             "Sobe o valor de humidade um passo com a seta (5 % por toque)."),
    EXPLAIN(&ui_HumCont, &ui_ScreenMain,
            "La incubadora humidifica hasta alcanzar la consigna. Vigila el "
            "deposito de agua: sin agua no puede humidificar y avisara.",
            "The incubator humidifies until the setpoint is reached. Watch "
            "the water tank: without water it cannot humidify and will warn.",
            "L'incubateur humidifie jusqu'a la consigne. Surveillez le "
            "reservoir d'eau : sans eau il ne peut pas humidifier et "
            "avertira.",
            "A incubadora humidifica ate atingir o valor definido. Vigia o "
            "deposito de agua: sem agua nao pode humidificar e vai avisar."),
    DO(&ui_HumToggleBtn, &ui_ScreenMain, goalHumOff,
       "Apaga la humedad con el mismo boton.",
       "Turn humidity off with the same button.",
       "Eteignez l'humidite avec le meme bouton.",
       "Desliga a humidade com o mesmo botao."),
    QUIZ(&ui_ScreenMain, &QUIZ_HUM,
         "Pregunta: para que sirve la humedad en la incubadora?",
         "Question: what is humidity for in the incubator?",
         "Question : a quoi sert l'humidite dans l'incubateur ?",
         "Pergunta: para que serve a humidade na incubadora?"),
};
LESSON_TABLE_IS_ASCII(HUM_STEPS);

// ---- E5: fototerapia segura -----------------------------------------------------

const Quiz QUIZ_PHOTO = {
    {T4("Cubrir los ojos del bebe", "Covering the baby's eyes",
        "Couvrir les yeux du bebe",
        "Cobrir os olhos do bebe"),
     T4("Subir la temperatura del aire", "Raising the air temperature",
        "Augmenter la temperature de l'air",
        "Subir a temperatura do ar"),
     T4("Apagar la humedad", "Turning humidity off",
        "Eteindre l'humidite",
        "Desligar a humidade")},
    0,
    T4("La luz de fototerapia dana la retina: los ojos del bebe deben estar "
       "cubiertos ANTES de encenderla. Por eso el equipo lo pregunta cada "
       "vez.",
       "Phototherapy light damages the retina: the baby's eyes must be "
       "covered BEFORE switching it on. That is why the device asks every "
       "time.",
       "La lumiere de phototherapie abime la retine : les yeux du bebe "
       "doivent etre couverts AVANT de l'allumer. C'est pourquoi l'appareil "
       "le demande chaque fois.",
       "A luz de fototerapia danifica a retina: os olhos do bebe devem "
       "estar cobertos ANTES de a acender. Por isso o equipamento "
       "pergunta sempre."),
};

constexpr Step PHOTO_STEPS[] = {
    EXPLAIN(&ui_PhotoCont, &ui_ScreenMain,
            "Fototerapia. Aqui la enciendes y, si quieres, programas los "
            "minutos de tratamiento. Recuerda: la luz es perjudicial para los "
            "ojos, hay que cubrirlos siempre antes.",
            "Phototherapy. Here you switch it on and, if you want, set the "
            "treatment minutes. Remember: the light harms the eyes, always "
            "cover them first.",
            "Phototherapie. Ici vous l'allumez et, si vous voulez, programmez "
            "les minutes de traitement. Rappel : la lumiere abime les yeux, "
            "couvrez-les toujours avant.",
            "Fototerapia. Aqui liga-la e, se quiseres, programas os minutos de "
            "tratamento. Lembra-te: a luz e prejudicial para os olhos, ha que "
            "cobri-los sempre antes."),
    DO(&ui_PhotoToggleBtn, &ui_ScreenMain, goalPhotoOnOrDialog,
       "Toca el boton de encendido de la fototerapia.",
       "Touch the phototherapy power button.",
       "Touchez le bouton de mise en marche de la phototherapie.",
       "Toca no botao de ligar da fototerapia."),
    FREE(&ui_ScreenMain, goalPhotoOn,
         "Selecciona a ZOE en la lista. Despues, en el aviso PROTECCION "
         "OCULAR OBLIGATORIA, pulsa ACTIVAR solo con los ojos cubiertos: la "
         "lampara se encendera de verdad.",
         "Select ZOE in the list. Then, in the EYE PROTECTION REQUIRED "
         "notice, press TURN ON only with the eyes covered: the lamp will "
         "really switch on.",
         "Selectionnez ZOE dans la liste. Puis, dans l'avis de protection "
         "oculaire, appuyez sur ACTIVER seulement les yeux couverts : la "
         "lampe s'allumera vraiment.",
         "Seleciona a ZOE na lista. Depois, no aviso de protecao ocular, "
         "toca em LIGAR so com os olhos cobertos: a lampada vai acender a "
         "serio."),
    EXPLAIN(&ui_PhotoTimerCont, &ui_ScreenMain,
            "La lampara esta encendida. Si quieres, programa un temporizador: "
            "la duracion con + y - (20 minutos cada toque), EMPEZAR, y la "
            "lampara se apaga sola al terminar. Sin temporizador sigue "
            "encendida hasta que la apagues.",
            "The lamp is on. If you want, set a timer: the duration with + "
            "and - (20 minutes per touch), START, and the lamp switches off by "
            "itself at the end. Without a timer it stays on until you switch "
            "it off.",
            "La lampe est allumee. Si vous voulez, programmez un minuteur : la "
            "duree avec + et - (20 minutes par appui), DEMARRER, et la lampe "
            "s'eteint seule a la fin. Sans minuteur elle reste allumee "
            "jusqu'a l'arret.",
            "A lampada esta acesa. Se quiseres, programa um temporizador: a "
            "duracao com + e - (20 minutos por toque), INICIAR, e a lampada "
            "apaga-se sozinha ao terminar. Sem temporizador fica acesa ate a "
            "desligares."),
    DO(&ui_PhotoToggleBtn, &ui_ScreenMain, goalPhotoOff,
       "Apaga la fototerapia con el boton de encendido.",
       "Turn phototherapy off with the power button.",
       "Eteignez la phototherapie avec le bouton marche/arret.",
       "Desliga a fototerapia com o botao de ligar."),
    QUIZ(&ui_ScreenMain, &QUIZ_PHOTO,
         "Pregunta: que hay que hacer SIEMPRE antes de encender la "
         "fototerapia?",
         "Question: what must ALWAYS be done before switching phototherapy "
         "on?",
         "Question : que faut-il TOUJOURS faire avant d'allumer la "
         "phototherapie ?",
         "Pergunta: o que ha que fazer SEMPRE antes de acender a "
         "fototerapia?"),
};
LESSON_TABLE_IS_ASCII(PHOTO_STEPS);

// ---- E6: atender una alarma -------------------------------------------------

const Quiz QUIZ_ALARM = {
    {T4("Apaga la alarma para siempre", "Turns the alarm off for good",
        "Eteint l'alarme definitivement",
        "Desliga a alarme para sempre"),
     T4("Silencia el sonido un tiempo; la alarma sigue activa y vuelve a "
        "sonar sola",
        "Mutes the sound for a while; the alarm stays active and sounds "
        "again by itself",
        "Coupe le son un moment ; l'alarme reste active et resonne seule",
        "Silencia o som um tempo; a alarme continua ativa e volta a tocar "
        "sozinha"),
     T4("Resuelve la causa de la alarma", "Fixes the cause of the alarm",
        "Corrige la cause de l'alarme",
        "Resolve a causa da alarme")},
    1,
    T4("SILENCIAR solo calla el sonido de esa alarma 10 minutos. La "
       "condicion sigue activa y el sonido vuelve solo si no se ha "
       "resuelto.",
       "SILENCE only mutes that alarm's sound for 10 minutes. The condition "
       "stays active and the sound comes back by itself if not resolved.",
       "SILENCE ne coupe le son de cette alarme que 10 minutes. La condition "
       "reste active et le son revient seul si elle n'est pas resolue.",
       "SILENCIAR so cala o som dessa alarme 10 minutos. A condicao continua "
       "ativa e o som volta sozinho se nao se resolveu."),
};

constexpr Step ALARM_STEPS[] = {
    EXPLAIN(&ui_AlarmButton, &ui_ScreenMain,
            "Cuando suena una alarma, lo primero es leer QUE pasa y QUE hacer. "
            "Todo esta en el centro de alarmas.",
            "When an alarm sounds, first read WHAT is happening and WHAT to "
            "do. It is all in the alarm center.",
            "Quand une alarme sonne, lisez d'abord CE QUI se passe et QUE "
            "faire. Tout est dans le centre d'alarmes.",
            "Quando toca uma alarme, o primeiro e ler O QUE se passa e O QUE "
            "fazer. Esta tudo no centro de alarmes."),
    DO(&ui_AlarmButton, &ui_ScreenMain, goalAlarmCenterOpen,
       "Toca la campana. Dentro, cada alarma activa muestra su titulo, la "
       "accion recomendada y su boton SILENCIAR, que calla el sonido 10 "
       "minutos. Cuando lo hayas visto, cierra con la X.",
       "Touch the bell. Inside, each active alarm shows its title, the "
       "recommended action and its SILENCE button, which mutes the sound for "
       "10 minutes. When done, close with the X.",
       "Touchez la cloche. Chaque alarme active y montre son titre, l'action "
       "recommandee et son bouton SILENCE, qui coupe le son 10 minutes. "
       "Ensuite, fermez avec la X.",
       "Toca no sino. La dentro, cada alarme ativa mostra o seu titulo, a "
       "acao recomendada e o seu botao SILENCIAR, que cala o som 10 minutos. "
       "Quando o tiveres visto, fecha com o X."),
    FREE(&ui_ScreenMain, goalAlarmCenterClosed,
         "Lee la lista de alarmas y la accion recomendada. Cierra el centro "
         "de alarmas con la X para continuar.",
         "Read the alarm list and the recommended action. Close the alarm "
         "center with the X to continue.",
         "Lisez la liste des alarmes et l'action recommandee. Fermez le centre "
         "d'alarmes avec la X pour continuer.",
         "Le a lista de alarmes e a acao recomendada. Fecha o centro de "
         "alarmes com o X para continuar."),
    EXPLAIN(nullptr, &ui_ScreenMain,
            "SILENCIAR calla el sonido de esa alarma 10 minutos; la alarma "
            "sigue activa hasta que se resuelve su causa, y el sonido vuelve "
            "solo al acabar ese tiempo.",
            "SILENCE mutes that alarm's sound for 10 minutes; the alarm stays "
            "active until its cause is resolved, and the sound comes back by "
            "itself when the time is up.",
            "SILENCE coupe le son de cette alarme 10 minutes ; l'alarme reste "
            "active jusqu'a la resolution de sa cause, et le son revient seul "
            "a la fin de ce delai.",
            "SILENCIAR cala o som dessa alarme 10 minutos; a alarme continua "
            "ativa ate se resolver a sua causa, e o som volta sozinho ao "
            "acabar esse tempo."),
    DO(&ui_CheckImgMain, &ui_ScreenMain, goalAlarmCenterOpen,
       "Sin alarmas activas, la campana lleva un check verde. Tocalo: abre "
       "el mismo centro de alarmas, con el registro de las pasadas abajo. "
       "Luego cierra con la X.",
       "With no active alarms, the bell shows a green check. Touch it: it "
       "opens the same alarm center, with the log of past alarms at the "
       "bottom. Then close with the X.",
       "Sans alarme active, la cloche porte une coche verte. Touchez-la : "
       "elle ouvre le meme centre d'alarmes, avec le journal des alarmes "
       "passees en bas. Puis fermez avec la X.",
       "Sem alarmes ativas, o sino tem um visto verde. Toca-lhe: abre o "
       "mesmo centro de alarmes, com o registo das passadas em baixo. "
       "Depois fecha com o X."),
    FREE(&ui_ScreenMain, goalAlarmCenterClosed,
         "Abajo esta el registro de alarmas pasadas. Cierra con la X para "
         "continuar.",
         "The log of past alarms is at the bottom. Close with the X to "
         "continue.",
         "Le journal des alarmes passees est en bas. Fermez avec la X pour "
         "continuer.",
         "Em baixo esta o registo de alarmes passadas. Fecha com o X para "
         "continuar."),
    QUIZ(&ui_ScreenMain, &QUIZ_ALARM,
         "Pregunta: que hace el boton SILENCIAR de una alarma?",
         "Question: what does an alarm's SILENCE button do?",
         "Question : que fait le bouton SILENCE d'une alarme ?",
         "Pergunta: o que faz o botao SILENCIAR de uma alarme?"),
};
LESSON_TABLE_IS_ASCII(ALARM_STEPS);

// ---- E7: salida del bebe ---------------------------------------------------------

const Quiz QUIZ_EXIT = {
    {T4("Es lo mismo que el alta", "It is the same as discharge",
        "C'est la meme chose que la sortie",
        "E o mesmo que a alta"),
     T4("El bebe sale un rato con la madre y su registro sigue activo",
        "The baby goes out with the mother for a while and the record stays "
        "active",
        "Le bebe sort un moment avec la mere et son dossier reste actif",
        "O bebe sai um bocado com a mae e o seu registo continua ativo"),
     T4("Se borra el registro del bebe", "The baby record is deleted",
        "Le dossier du bebe est efface",
        "Apaga-se o registo do bebe")},
    1,
    T4("Metodo canguro: el bebe sale con la madre y vuelve. El registro sigue "
       "activo y se cuenta la salida. El alta cierra el registro con su "
       "resultado.",
       "Kangaroo care: the baby goes out with the mother and comes back. The "
       "record stays active and the exit is counted. Discharge closes the "
       "record with its outcome.",
       "Methode kangourou : le bebe sort avec la mere et revient. Le dossier "
       "reste actif et la sortie est comptee. La sortie definitive clot le "
       "dossier avec son resultat.",
       "Metodo canguru: o bebe sai com a mae e volta. O registo continua "
       "ativo e a saida e contada. A alta fecha o registo com o seu "
       "resultado."),
};

constexpr Step EXIT_STEPS[] = {
    EXPLAIN(&ui_TempToggleBtn, &ui_ScreenMain,
            "Cuando apagas la ultima terapia activa, el equipo entiende que el "
            "bebe sale y te pregunta por que: con la madre (canguro) o alta "
            "definitiva.",
            "When you switch off the last active therapy, the device "
            "understands the baby is leaving and asks why: with the mother "
            "(kangaroo) or final discharge.",
            "Quand vous eteignez la derniere therapie active, l'appareil "
            "comprend que le bebe sort et demande pourquoi : avec la mere "
            "(kangourou) ou sortie definitive.",
            "Quando desligas a ultima terapia ativa, o equipamento entende que "
            "o bebe sai e pergunta-te porque: com a mae (canguru) ou alta "
            "definitiva."),
    DO(&ui_TempToggleBtn, &ui_ScreenMain, goalWizardOpen,
       "Primero necesitamos un bebe de practica: enciende el control de "
       "temperatura y completa el asistente.",
       "First we need a practice baby: turn temperature control on and "
       "complete the assistant.",
       "Il nous faut d'abord un bebe d'exercice : allumez le controle de "
       "temperature et completez l'assistant.",
       "Primeiro precisamos de um bebe de pratica: liga o controlo de "
       "temperatura e completa o assistente."),
    FREE(&ui_ScreenMain, goalTrainingBabyAdmitted,
         "Selecciona a ZOE, introduce peso y dias de vida y pulsa APLICAR.",
         "Select ZOE, enter weight and days of life and press APPLY.",
         "Selectionnez ZOE, saisissez poids et jours de vie et APPLIQUER.",
         "Seleciona a ZOE, introduz peso e dias de vida e toca em APLICAR."),
    DO_ENTER(nullptr, &ui_ScreenMain, goalSettled, enterSettle,
             "ZOE ya esta en la incubadora con el control encendido. Espera "
             "unos segundos: el equipo solo pregunta por la salida si el "
             "control llevaba un rato encendido.",
             "ZOE is now in the incubator with the control on. Wait a few "
             "seconds: the device only asks about the exit if the control had "
             "been on for a while.",
             "ZOE est dans l'incubateur avec le controle allume. Attendez "
             "quelques secondes : l'appareil ne demande la sortie que si le "
             "controle etait allume depuis un moment.",
             "A ZOE ja esta na incubadora com o controlo ligado. Espera uns "
             "segundos: o equipamento so pergunta pela saida se o controlo "
             "estava ligado ha algum tempo."),
    // Paso libre y no "hacer" sobre el toggle: el dialogo de salida cuelga de
    // ui_ScreenMain, por debajo del overlay, y con sombras no se podria tocar.
    FREE_ENTER(&ui_ScreenMain, goalExitDone, enterExitStep,
             "Apaga el control de temperatura. En el dialogo elige ALTA, "
             "indica el resultado y, si procede, la causa. En formacion no se "
             "guarda nada.",
             "Turn temperature control off. In the dialog choose DISCHARGE, "
             "give the outcome and, if applicable, the cause. In training "
             "nothing is saved.",
             "Eteignez le controle de temperature. Dans la boite choisissez "
             "SORTIE, indiquez le resultat et, si besoin, la cause. En "
             "formation rien n'est enregistre.",
             "Desliga o controlo de temperatura. No dialogo escolhe ALTA, "
             "indica o resultado e, se for o caso, a causa. Em formacao nada "
             "fica guardado."),
    EXPLAIN(nullptr, &ui_ScreenMain,
            "El alta cierra el registro: dias de estancia, pesos, horas de "
            "terapia y resultado quedan en el historial y en el servidor. Un "
            "nuevo bebe empieza de cero.",
            "Discharge closes the record: stay days, weights, therapy hours "
            "and outcome go to the history and the server. A new baby starts "
            "from scratch.",
            "La sortie clot le dossier : jours de sejour, poids, heures de "
            "therapie et resultat vont dans l'historique et au serveur. Un "
            "nouveau bebe repart de zero.",
            "A alta fecha o registo: dias de estadia, pesos, horas de terapia "
            "e resultado ficam no historico e no servidor. Um bebe novo comeca "
            "do zero."),
    QUIZ(&ui_ScreenMain, &QUIZ_EXIT,
         "Pregunta: que significa la salida CON LA MADRE?",
         "Question: what does exit WITH THE MOTHER mean?",
         "Question : que signifie la sortie AVEC LA MERE ?",
         "Pergunta: o que significa a saida COM A MAE?"),
};
LESSON_TABLE_IS_ASCII(EXIT_STEPS);

// ---- E8: bloqueo de pantalla -------------------------------------------------------

const Quiz QUIZ_LOCK = {
    {T4("Deja de medir y de regular", "It stops measuring and regulating",
        "Il cesse de mesurer et de reguler",
        "Deixa de medir e de regular"),
     T4("Solo ignora toques; todo sigue funcionando y las alarmas se ven",
        "It only ignores touches; everything keeps working and alarms show",
        "Il ignore seulement les touches ; tout fonctionne et les alarmes "
        "s'affichent",
        "So ignora toques; tudo continua a funcionar e as alarmes veem-se"),
     T4("Apaga la pantalla del todo", "It switches the screen fully off",
        "Il eteint completement l'ecran",
        "Desliga o ecra por completo")},
    1,
    T4("El bloqueo evita toques accidentales, nada mas. La incubadora sigue "
       "regulando, la pantalla muestra los valores y las alarmas se ven y "
       "suenan igual.",
       "Locking prevents accidental touches, nothing more. The incubator "
       "keeps regulating, the screen shows the values and alarms show and "
       "sound as usual.",
       "Le verrouillage evite les touches accidentelles, rien de plus. "
       "L'incubateur continue de reguler, l'ecran montre les valeurs et les "
       "alarmes s'affichent et sonnent.",
       "O bloqueio evita toques acidentais, mais nada. A incubadora "
       "continua a regular, o ecra mostra os valores e as alarmes veem-se "
       "e tocam na mesma."),
};

constexpr Step LOCK_STEPS[] = {
    EXPLAIN(&ui_ImgButton1, &ui_ScreenMain,
            "El candado bloquea la pantalla para que un roce no cambie nada. "
            "Tras 20 segundos sin tocar se bloquea sola; el anillo muestra el "
            "tiempo que falta.",
            "The padlock locks the screen so a brush does not change "
            "anything. After 20 seconds without touching it locks by itself; "
            "the ring shows the time left.",
            "Le cadenas verrouille l'ecran pour qu'un frolement ne change "
            "rien. Apres 20 secondes sans contact il se verrouille seul ; "
            "l'anneau montre le temps restant.",
            "O fecho bloqueia o ecra para que um roce nao mude nada. Apos 20 "
            "segundos sem toque bloqueia sozinho; o anel mostra o tempo que "
            "falta."),
    DO(&ui_ImgButton1, &ui_ScreenMain, goalLocked,
       "Toca el candado para bloquear.", "Touch the padlock to lock.",
       "Touchez le cadenas pour verrouiller.",
       "Toca no fecho para bloquear."),
    EXPLAIN(nullptr, &ui_ScreenLock,
            "Pantalla bloqueada: siguen visibles temperaturas, humedad y "
            "alarmas. Los toques no cambian nada.",
            "Locked screen: temperatures, humidity and alarms stay visible. "
            "Touches change nothing.",
            "Ecran verrouille : temperatures, humidite et alarmes restent "
            "visibles. Les touches ne changent rien.",
            "Ecra bloqueado: continuam visiveis temperaturas, humidade e "
            "alarmes. Os toques nao mudam nada."),
    DO(&ui_ScreenLock, &ui_ScreenLock, goalUnlockPopup,
       "Toca en cualquier punto de la pantalla: aparece el boton de "
       "desbloqueo.",
       "Touch anywhere on the screen: the unlock button appears.",
       "Touchez n'importe ou sur l'ecran : le bouton de deverrouillage "
       "apparait.",
       "Toca em qualquer ponto do ecra: aparece o botao de desbloqueio."),
    // El candado y no el recuadro entero: el recuadro mide 420x300 y el motor
    // le ponia el bocadillo lateral encima, tapando el candado y tragandose
    // los toques de su mitad izquierda. Cualquier hijo del recuadro desbloquea
    // (add_unlock_press_cb_recursive), asi que basta con el candado.
    DO(&ui_LockButton2, &ui_ScreenLock, goalUnlocked,
       "Manten pulsado el candado hasta que el borde del recuadro se rellene "
       "del todo.",
       "Hold the padlock until the border of the box fills up completely.",
       "Maintenez le cadenas jusqu'a ce que le bord du cadre soit "
       "entierement rempli.",
       "Mantem premido o cadeado ate o contorno do quadro ficar todo "
       "preenchido."),
    QUIZ(&ui_ScreenMain, &QUIZ_LOCK,
         "Pregunta: que hace la incubadora mientras la pantalla esta "
         "bloqueada?",
         "Question: what does the incubator do while the screen is locked?",
         "Question : que fait l'incubateur pendant que l'ecran est "
         "verrouille ?",
         "Pergunta: o que faz a incubadora enquanto o ecra esta bloqueado?"),
};
LESSON_TABLE_IS_ASCII(LOCK_STEPS);

// ---- E10: ajustar la hora ----------------------------------------------------------

const Quiz QUIZ_TIME = {
    {T4("Solo para mostrarla en el heading", "Only to show it in the heading",
        "Seulement pour l'afficher dans l'en-tete",
        "So para a mostrar no cabecalho"),
     T4("Porque marca la hora de pesos, altas y alarmas en el historial",
        "Because it timestamps weights, discharges and alarms in the history",
        "Parce qu'elle date poids, sorties et alarmes dans l'historique",
        "Porque marca a hora de pesos, altas e alarmes no historico"),
     T4("Para conectarse al servidor", "To connect to the server",
        "Pour se connecter au serveur",
        "Para se ligar ao servidor")},
    1,
    T4("Todo lo que se registra (pesos, salidas, alarmas) lleva la hora del "
       "equipo. Con la hora mal, el historial clinico queda mal fechado.",
       "Everything recorded (weights, exits, alarms) carries the device time. "
       "With a wrong time, the clinical history is misdated.",
       "Tout ce qui est enregistre (poids, sorties, alarmes) porte l'heure de "
       "l'appareil. Avec une heure fausse, l'historique clinique est mal "
       "date.",
       "Tudo o que se regista (pesos, saidas, alarmes) leva a hora do "
       "equipamento. Com a hora errada, o historico clinico fica mal "
       "datado."),
};

constexpr Step TIME_STEPS[] = {
    DO(&ui_MenuButton, &ui_ScreenMain, goalMenuOpen,
       "Toca el boton MENU (las tres rayas, arriba a la derecha).",
       "Touch the MENU button (the three lines, top right).",
       "Touchez le bouton MENU (les trois traits, en haut a droite).",
       "Toca no botao MENU (as tres riscas, em cima a direita)."),
    DO(&ui_MenuTimeBtn, &ui_ScreenMain, goalTimeOpen,
       "Toca FECHA Y HORA para ajustar la hora.",
       "Touch DATE AND TIME to set the time.",
       "Touchez DATE ET HEURE pour regler l'heure.",
       "Toca em DATA E HORA para acertar a hora."),
    FREE(&ui_ScreenMain, goalTimeClosed,
         "Teclea dia, mes, ano, hora y minutos (10 cifras) y pulsa APLICAR. "
         "En formacion la placa no cambia la hora: el dialogo se cierra solo "
         "con el aviso Hora ajustada.",
         "Type day, month, year, hour and minutes (10 digits) and press "
         "APPLY. In training the board does not change the time: the dialog "
         "closes by itself with the notice Time set.",
         "Saisissez jour, mois, annee, heure et minutes (10 chiffres) et "
         "APPLIQUER. En formation la carte ne change pas l'heure : la boite "
         "se ferme seule avec l'avis Heure ajustee.",
         "Escreve dia, mes, ano, hora e minutos (10 algarismos) e toca em "
         "APLICAR. Em formacao a placa nao muda a hora: o dialogo fecha-se "
         "sozinho com o aviso Hora acertada."),
    EXPLAIN(&ui_ClockCont, &ui_ScreenMain,
            "Si el equipo tiene red, la hora se sincroniza sola. Sin red, "
            "revisala al encender: de ella dependen las fechas del historial.",
            "With a network the time syncs by itself. Without one, check it "
            "at power-on: the history dates depend on it.",
            "Avec un reseau l'heure se synchronise seule. Sans reseau, "
            "verifiez-la a l'allumage : les dates de l'historique en "
            "dependent.",
            "Se o equipamento tiver rede, a hora sincroniza-se sozinha. Sem "
            "rede, verifica-a ao ligar: dela dependem as datas do historico."),
    QUIZ(&ui_ScreenMain, &QUIZ_TIME,
         "Pregunta: por que importa que la hora sea correcta?",
         "Question: why does a correct time matter?",
         "Question : pourquoi l'heure correcte est-elle importante ?",
         "Pergunta: porque importa que a hora esteja certa?"),
};
LESSON_TABLE_IS_ASCII(TIME_STEPS);

// ---- E11: contactar con soporte ------------------------------------------------------

constexpr Step SUPPORT_STEPS[] = {
    DO(&ui_MenuButton, &ui_ScreenMain, goalMenuOpen,
       "Toca el boton MENU (las tres rayas, arriba a la derecha).",
       "Touch the MENU button (the three lines, top right).",
       "Touchez le bouton MENU (les trois traits, en haut a droite).",
       "Toca no botao MENU (as tres riscas, em cima a direita)."),
    DO(&ui_MenuHelpBtn, &ui_ScreenMain, goalHelpOpen,
       "Toca AYUDA.", "Touch HELP.", "Touchez AIDE.", "Toca em AJUDA."),
    FREE(&ui_ScreenMain, goalHelpClosed,
         "Elige CONTACTAR SOPORTE. El QR abre un correo con el numero de "
         "serie y el estado del equipo ya rellenos: solo escribes tu consulta. "
         "Cierra con la X para continuar.",
         "Choose CONTACT SUPPORT. The QR opens an email with the serial "
         "number and device status already filled in: you just type your "
         "question. Close with the X to continue.",
         "Choisissez CONTACTER LE SUPPORT. Le QR ouvre un e-mail avec le "
         "numero de serie et l'etat de l'appareil deja remplis. Fermez avec "
         "la X pour continuer.",
         "Escolhe CONTACTAR O SUPORTE. O QR abre um email com o numero de "
         "serie e o estado do equipamento ja preenchidos: so escreves a tua "
         "questao. Fecha com o X para continuar."),
    EXPLAIN(&ui_MenuButton, &ui_ScreenMain,
            "En MENU > AYUDA tienes tambien el VIDEO TUTORIAL (QR a la web) y "
            "estos cursos en TUTORIAL GUIADO. Fin del curso de enfermeria.",
            "MENU > HELP also has the VIDEO TUTORIAL (QR to the website) and "
            "these courses under GUIDED TUTORIAL. End of the nursing course.",
            "MENU > AIDE propose aussi le TUTORIEL VIDEO (QR vers le site) et "
            "ces cours dans TUTORIEL GUIDE. Fin du cours de soins infirmiers.",
            "Em MENU > AJUDA tens tambem o VIDEO TUTORIAL (QR para o site) e "
            "estes cursos em TUTORIAL GUIADO. Fim do curso de enfermagem."),
};
LESSON_TABLE_IS_ASCII(SUPPORT_STEPS);

#define LESSON(id, es, en, fr, pt, steps)                                          \
  { id, T4(es, en, fr, pt), steps, (uint8_t)(sizeof(steps) / sizeof(steps[0])), \
    LESSON_INTERACTIVE, nullptr }
// Igual, pero solo se lista si `avail()` es verdadero (opcion de Ajustes).
#define LESSON_IF(id, es, en, fr, pt, steps, avail)                                \
  { id, T4(es, en, fr, pt), steps, (uint8_t)(sizeof(steps) / sizeof(steps[0])), \
    LESSON_INTERACTIVE, avail }

const Lesson NURSE_LESSONS[] = {
    LESSON_INTRO,
    LESSON(1, "Registrar y seguir a un bebe", "Registering and following a baby",
           "Enregistrer et suivre un bebe",
           "Registar e seguir um bebe", BABY_STEPS),
    LESSON(2, "Temperatura por aire", "Air temperature", "Temperature par air",
                                                         "Temperatura por ar",
           AIR_STEPS),
    LESSON_IF(3, "Control por piel y sonda", "Skin control and probe",
              "Controle peau et sonde",
              "Controlo por pele e sonda", SKIN_STEPS, availSkin),
    LESSON_IF(4, "Humedad", "Humidity", "Humidite",
                                        "Humidade", HUM_STEPS, availHum),
    LESSON(5, "Fototerapia segura", "Safe phototherapy",
           "Phototherapie sure",
           "Fototerapia segura", PHOTO_STEPS),
    LESSON(6, "Atender una alarma", "Handling an alarm", "Gerer une alarme",
                                                         "Atender uma alarme",
           ALARM_STEPS),
    LESSON(7, "Salida del bebe", "Baby exit", "Sortie du bebe",
                                              "Saida do bebe", EXIT_STEPS),
    LESSON(8, "Bloqueo de pantalla", "Screen lock", "Verrouillage de l'ecran",
                                                    "Bloqueio de ecra",
           LOCK_STEPS),
    // La leccion 9 ("Tendencia") se retiro con el boton TREND de la pantalla
    // de bloqueo (tanda de fabricacion 2026-09-17): sin ese boton no habia
    // forma de completarla. Se deja el hueco en la numeracion a proposito, en
    // vez de renumerar, para no cambiar el nombre de las dos siguientes.
    // OJO: el progreso en NVS va por posicion en este array, no por id, asi
    // que el hueco NO conserva el progreso: lo guardado como "Tendencia" se
    // lee ahora como "Ajustar la hora" (y "Hora" como "Soporte").
    LESSON(10, "Ajustar la hora", "Setting the time", "Regler l'heure",
                                                      "Acertar a hora",
           TIME_STEPS),
    LESSON(11, "Contactar con soporte", "Contacting support",
           "Contacter le support",
           "Contactar o suporte", SUPPORT_STEPS),
};

}  // namespace

const Course COURSE_NURSE = {
    TRAINING_COURSE_NURSE,
    T4("Enfermeria", "Nursing", "Soins infirmiers",
                                "Enfermagem"),
    T4("Uso clinico: bebes, temperatura, humedad, fototerapia y alarmas.",
       "Clinical use: babies, temperature, humidity, phototherapy and alarms.",
       "Usage clinique : bebes, temperature, humidite, phototherapie et alarmes.",
       "Uso clinico: bebes, temperatura, humidade, fototerapia e alarmes."),
    NURSE_LESSONS,
    (uint8_t)(sizeof(NURSE_LESSONS) / sizeof(NURSE_LESSONS[0])),
};
