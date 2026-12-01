#include "MainWindow.h"

#include <QFileDialog>
#include <QSettings>
#include <QStackedWidget>

#include "PantallaEntrada.h"
#include "ui_mainwindow.h"
#include "TimelineWidget.h"

// Las tres piezas de logica pura de v0.4: convierten en datos lo que el motor escribe
// (el log de la autocomprobacion, los tres censos y el CSV del extractor). Viven aparte y
// sin un solo QWidget para poder probarse sin pantalla — ver gui/tests/.
#include "CensusModel.h"
#include "ExtractPlan.h"
#include "Ajustes.h"
#include "VentanaMedio.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QMenuBar>
#include <QDesktopServices>
#include <QFileDialog>
#include <QCloseEvent>
#include <QMessageBox>
#include <QStandardPaths>
#include <QUrl>
#include <QDir>
#include <QFileInfo>
#include <QTextCursor>
#include <QDateTime>
#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , process(new QProcess(this))
    , detect_(new QProcess(this))
{
    ui->setupUi(this);
    setupUiState();
    montaMenuApariencia();
    montaEntrada();

    connect(ui->btnBrowseReference, &QPushButton::clicked, this, &MainWindow::browseReference);
    connect(ui->btnBrowseDamaged, &QPushButton::clicked, this, &MainWindow::browseDamaged);
    connect(ui->btnBrowseOutput, &QPushButton::clicked, this, &MainWindow::browseOutput);
    connect(ui->btnStart, &QPushButton::clicked, this, &MainWindow::startRepair);
    connect(ui->btnCopyCommand, &QPushButton::clicked, this, &MainWindow::copyCommand);
    connect(ui->btnOpenOutput, &QPushButton::clicked, this, &MainWindow::openOutputFolder);
    connect(ui->comboMode, &QComboBox::currentIndexChanged, this, &MainWindow::modeChanged);
    connect(ui->editReferencePath, &QLineEdit::textChanged, this,
            [this]() { ui->txtCommandPreview->setPlainText(buildCommandPreview()); });
    connect(ui->editDamagedPath, &QLineEdit::textChanged, this, [this]() {
        ui->txtCommandPreview->setPlainText(buildCommandPreview());
        detectFormat();
    });
    connect(ui->editOutputPath, &QLineEdit::textChanged, this,
            [this]() { ui->txtCommandPreview->setPlainText(buildCommandPreview()); });
    connect(ui->comboEngine, &QComboBox::currentIndexChanged, this, &MainWindow::optionsChanged);
    connect(ui->comboRefSource, &QComboBox::currentIndexChanged, this, &MainWindow::optionsChanged);
    connect(ui->checkTolerant, &QCheckBox::toggled, this, &MainWindow::optionsChanged);
    connect(ui->checkTolerantDeep, &QCheckBox::toggled, this, &MainWindow::optionsChanged);
    connect(ui->checkVerbose, &QCheckBox::toggled, this, &MainWindow::optionsChanged);
    // Sin estas dos, las casillas se marcan y la vista previa NO cambia: el comando sigue
    // diciendo lo de antes mientras la casilla dice otra cosa. Lo cazo el banco sin
    // pantalla nada mas anadirlas — es justo la familia de fallo de la deuda 2, la
    // interfaz enseñando una cosa y el motor recibiendo otra.
    connect(ui->checkDryRun, &QCheckBox::toggled, this, &MainWindow::optionsChanged);
    connect(ui->checkFullCheck, &QCheckBox::toggled, this, &MainWindow::optionsChanged);

    connect(process, &QProcess::readyReadStandardOutput, this, &MainWindow::handleProcessOutput);
    connect(process, &QProcess::readyReadStandardError, this, &MainWindow::handleProcessOutput);
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, &MainWindow::handleProcessFinished);

    connect(detect_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, &MainWindow::handleDetectFinished);

    ui->txtCommandPreview->setPlainText(buildCommandPreview());
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (process->state() != QProcess::NotRunning) {
        const auto answer = QMessageBox::question(this, "Reparación en marcha",
            "Hay una reparación ejecutándose. Cerrar ahora la mataría a mitad de "
            "escritura y el archivo de salida quedaría corrupto.\n\n¿Cerrar de todos modos?",
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            event->ignore();
            return;
        }
        pendingRuns_.clear();
        process->kill();
        process->waitForFinished(1500);
    }
    if (detect_->state() != QProcess::NotRunning) {
        detect_->kill();
        detect_->waitForFinished(500);
    }
    event->accept();
}


// --- v0.5 paso 1: las dos pieles ------------------------------------------------------

void MainWindow::montaMenuApariencia()
{
    // Barra de MENU y no un control en la ventana: la regla de esta interfaz desde v0.4 es
    // que los cambios no muevan el diseno, porque quien la programa no puede verla. Un menu
    // nuevo no desplaza ni un pixel de lo que ya hay, y ademas deja el sitio preparado para
    // la pantalla de Apariencia entera que describe DISENO-APARIENCIA.md.
    QMenu *menu = menuBar()->addMenu(tr("&Apariencia"));
    QActionGroup *grupo = new QActionGroup(this);
    grupo->setExclusive(true);

    auto anade = [&](Piel p) {
        QAction *a = menu->addAction(nombreDePiel(p));
        a->setCheckable(true);
        grupo->addAction(a);
        connect(a, &QAction::triggered, this, [this, p]() { cambiaPiel(p); });
        return a;
    };
    accionSistema_ = anade(Piel::Sistema);
    accionClaro_   = anade(Piel::Claro);
    accionOscuro_  = anade(Piel::Oscuro);

    // El mapa del medio va en su propio menu y en su propia ventana: la principal es un
    // formulario y esto es un lienzo, y meterlo dentro moveria la unica pantalla que ya
    // funciona.
    QMenu *ver = menuBar()->addMenu(tr("&Ver"));
    // La misma salida que el boton de la barra, tambien en el menu: quien no ve el boton lo
    // busca aqui, y una sola forma de volver es una forma de perderse.
    QAction *aInicio = ver->addAction(tr("Modo fácil"));
    aInicio->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Home));
    connect(aInicio, &QAction::triggered, this, &MainWindow::vuelveAEntrada);
    ver->addSeparator();
    QAction *aMapa = ver->addAction(tr("Mapa del medio…"));
    connect(aMapa, &QAction::triggered, this, &MainWindow::abreMapaDelMedio);

    // Se marca lo GUARDADO, no lo efectivo: si alguien pidio seguir al sistema, el menu
    // tiene que decir "Seguir al sistema" aunque hoy el sistema este en claro. Marcar
    // 'Claro' ahi convertiria la eleccion en otra cosa sin avisar.
    const Piel actual = pielGuardada();
    if (actual == Piel::Claro) accionClaro_->setChecked(true);
    else if (actual == Piel::Oscuro) accionOscuro_->setChecked(true);
    else accionSistema_->setChecked(true);
}

void MainWindow::cambiaPiel(Piel p)
{
    guardaPiel(p);
    if (qApp) aplicaPiel(*qApp, p);
    // Cambiar la paleta de la aplicacion no repinta sola a los widgets que se dibujan a
    // mano. TimelineWidget lee palette() dentro de su paintEvent, asi que sin esto se
    // queda con los colores viejos hasta que algo lo toque — y parece que el tema no ha
    // llegado ahi.
    update();
    for (QWidget *w : findChildren<QWidget *>()) w->update();

    // Y LA PANTALLA DE ENTRADA SE REHACE ENTERA, porque un 'update()' no le sirve.
    //
    // Sus colores no salen de la paleta: son hojas de estilo con valores literales y un
    // pixmap dibujado a mano, todo fijado EN EL CONSTRUCTOR con la piel que hubiera
    // entonces. Al cambiar de tema el fondo cambiaba —ese si lo pinta 'paintEvent' pidiendo
    // la piel actual— y lo demas se quedaba con los colores viejos: en la piel clara los
    // iconos salian casi blancos sobre blanco, los botones secundarios ilegibles y el enlace
    // del pie invisible. Juan lo mando en una captura: "roto el modo claro".
    //
    // Se reconstruye en vez de repasar widget por widget A PROPOSITO: la pantalla se crea en
    // milisegundos y asi es IMPOSIBLE olvidarse de uno. Repasarlos a mano habria dejado el
    // mismo fallo esperando en el primer widget que alguien añada mañana.
    rehazEntrada();
}

void MainWindow::rehazEntrada()
{
    if (!entrada_ || !pilas_) return;

    const QString ultimo = QSettings().value("ultimoTrabajo").toString();
    const int visible = pilas_->currentIndex();
    // LA PUERTA ABIERTA Y LA OPCION ELEGIDA SE CONSERVAN.
    //
    // Reconstruir la pantalla entera es lo correcto para el color y era gratis mientras la
    // pantalla no tuviera memoria. Ahora la tiene: si alguien abre la puerta del disco,
    // baja a «Qué merece releerse» y cambia de piel, la pantalla nueva nace con la primera
    // puerta y la primera opcion, y su eleccion se pierde sin que nada lo diga.
    const PantallaEntrada::Puerta puerta = entrada_->puertaAbierta();
    const int opcion = entrada_->opcionElegida();

    PantallaEntrada *nueva = new PantallaEntrada(this);
    nueva->abrePuerta(puerta);
    nueva->eligeOpcion(opcion);
    connect(nueva, &PantallaEntrada::puertaElegida, this, &MainWindow::eligePuerta);
    connect(nueva, &PantallaEntrada::modoAvanzado, this, [this]() {
        pilas_->setCurrentIndex(1);
    });
    nueva->ponEstado(tr("Listo"), true);
    nueva->ponUltimoTrabajo(ultimo);

    pilas_->insertWidget(0, nueva);
    pilas_->removeWidget(entrada_);
    // Igual que en la fila de tarjetas: 'removeWidget' la saca de la PILA pero la deja
    // colgando de la ventana, asi que 'findChild<PantallaEntrada*>()' devuelve la VIEJA
    // —es la primera de la lista de hijos— hasta que la destruccion diferida ocurra. Un
    // banco que consulte el estado ahi mira la pantalla que se acaba de tirar.
    entrada_->hide();
    entrada_->setParent(nullptr);
    entrada_->deleteLater();
    entrada_ = nueva;
    pilas_->setCurrentIndex(visible);

    // El boton de salida de la consola tiene el mismo problema y la misma cura, pero el si
    // se puede reestilar suelto: es uno solo y se encuentra por su nombre.
    if (QPushButton *b = findChild<QPushButton *>("botonModoFacil")) {
        const PielTokens tk = tokensActuales();
        b->setStyleSheet(QString("QPushButton { border: 1px solid %1; background: %2; "
                                 "padding: 5px 14px; font-size: 13px; color: %3; }"
                                 "QPushButton:hover { border-color: %3; }")
                             .arg(tk.tenue.name(), tk.papel.name(), tk.ink.name()));
        if (QWidget *barra = b->parentWidget()) {
            QPalette pb = barra->palette();
            pb.setColor(QPalette::Window, tk.panel);
            barra->setPalette(pb);
        }
    }
}


void MainWindow::abreMapaDelMedio()
{
    const QString img = ui->editDamagedPath->text().trimmed();
    if (img.isEmpty()) {
        QMessageBox::information(this, tr("Falta la imagen"),
            tr("Pon arriba la imagen de disco (.img, .dd…) que quieres mirar.\n\n"
               "El mapa se lee de «<imagen>.mapa.txt», que es lo que deja el clonador "
               "al copiar el disco. Sin ese fichero no hay nada que dibujar: el mapa "
               "sale de lo que se MIDIÓ al clonar, no del vídeo."));
        return;
    }
    if (!ventanaMedio_) ventanaMedio_ = new VentanaMedio(this);
    if (!ventanaMedio_->abre(img)) {
        // Se avisa y se abre igual: la ventana vacia dice de donde deberia salir el mapa,
        // que es mas util que no abrir nada y dejar al usuario adivinando.
        QMessageBox::warning(this, tr("Sin mapa del clonado"),
            tr("No se pudo leer «%1.mapa.txt».\n\n"
               "Ese fichero lo escribe el clonador (clonar.ps1) mientras copia el disco, "
               "y es el que sabe qué se pudo leer y qué no. Sin él, el censo dice dónde "
               "hay vídeo pero nadie sabe qué partes están rotas.").arg(img));
    }
    ventanaMedio_->show();
    ventanaMedio_->raise();
    ventanaMedio_->activateWindow();
}

void MainWindow::setupUiState()
{
    setWindowTitle("Untrunc GUI — rescate de vídeo dañado");
    resize(1200, 820);

    // El orden coincide con el enum Mode, y los cuatro primeros NO se mueven (ver la nota
    // del enum en MainWindow.h). Nombres en lenguaje de persona, no de flag: quien abre
    // esto no tiene por que saber que es un 'moov'.
    ui->comboMode->addItem("Reparar un vídeo dañado");
    ui->comboMode->addItem("Escanear imagen o disco (censo, sin referencia)");
    ui->comboMode->addItem("Rescatar imagen completa (todos los clips)");
    ui->comboMode->addItem("Crear un perfil de cámara (desde un vídeo sano)");
    ui->comboMode->addItem("Sacar los vídeos con su nombre y su fecha");
    ui->comboMode->addItem("Comprobar que salió todo");
    ui->comboMode->addItem("Buscar la mejor referencia y reparar");
    ui->comboMode->addItem("Plan: qué merece la pena releer del disco");
    ui->comboMode->addItem("¿Este vídeo está bien?");
    ui->comboMode->addItem("Rescatar un vídeo sin índice leyendo sus fotogramas");
    ui->comboMode->addItem("Recuperar los NOMBRES originales del disco");

    // El usuario no tiene por que saber si su camara graba XAVC, MPEG-TS o MP4 normal:
    // 'Automático' lo averigua con '-fingerprint'. El desplegable existe para poder
    // corregirlo cuando la deteccion no llega (un MP4 'hvc1' sin moov no se puede
    // identificar por su video: los parametros vivian en el moov).
    ui->comboEngine->addItem("Automático (detectar el formato)");
    ui->comboEngine->addItem("Sony XAVC / RSV");
    ui->comboEngine->addItem("MPEG-TS / AVCHD (.ts, .m2ts, .mts)");
    ui->comboEngine->addItem("MP4 / MOV genérico (iPhone, GoPro, DJI, Canon)");

    ui->comboRefSource->addItem("Un clip sano de la misma cámara");
    ui->comboRefSource->addItem("Una biblioteca de perfiles (elige solo)");

    ui->checkTolerant->setChecked(true);
    ui->checkTolerantDeep->setChecked(false);
    // El ensayo va MARCADO por defecto: '-extract' puede escribir cientos de GB en discos
    // ajenos, y la primera vez que alguien pulsa ese boton conviene que solo le enseñe el
    // plan. Desmarcarlo es un gesto consciente; escribir 500 GB sin querer, no se deshace.
    ui->checkDryRun->setChecked(true);
    ui->checkFullCheck->setChecked(false);
    ui->checkVerbose->setChecked(false);
    ui->progressRepair->setValue(0);
    ui->labelStatus->setText("Listo");

    const QString docsPath = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    ui->editOutputPath->setText(docsPath + "/UntruncOutput");

    modeChanged(0);
    appendLog("Listo. Elige un modo, los archivos, y presiona el botón de inicio.");
}

MainWindow::Mode MainWindow::currentMode() const
{
    return static_cast<Mode>(ui->comboMode->currentIndex());
}

MainWindow::Engine MainWindow::currentEngine() const
{
    return static_cast<Engine>(ui->comboEngine->currentIndex());
}

MainWindow::Engine MainWindow::effectiveEngine() const
{
    const Engine chosen = currentEngine();
    if (chosen != EngineAuto)
        return chosen;
    // 'Automático' solo vale si la deteccion corresponde al fichero elegido AHORA
    if (detectedEngine_ != EngineAuto && detectedFor_ == ui->editDamagedPath->text())
        return detectedEngine_;
    return EngineGeneric;   // lo mas conservador: el camino clasico no asume balizas
}

MainWindow::RefSource MainWindow::currentRefSource() const
{
    return static_cast<RefSource>(ui->comboRefSource->currentIndex());
}

void MainWindow::optionsChanged()
{
    // La tolerancia SOLO existe en el camino generico (ISO-BMFF): los caminos Sony y
    // MPEG-TS traen sus propias capas y estos flags no les llegan. Dejar la casilla
    // marcada y activa ahi seria mentirle al usuario, asi que se apaga y se dice por que.
    const Mode mode = currentMode();
    bool applies = false;
    QString why;
    if (mode == ModeRepair) {
        if (currentRefSource() == RefLibrary) {
            applies = true;   // '-profile-repair' despacha, y aplica si toca el generico
        } else if (effectiveEngine() == EngineGeneric) {
            applies = true;
        } else {
            why = (effectiveEngine() == EngineSony)
                ? " — el camino Sony trae la suya propia"
                : " — el camino MPEG-TS trae la suya propia";
        }
    } else if (mode == ModeCarve) {
        applies = (currentEngine() == EngineGeneric);
        if (!applies) why = " — solo para MP4/MOV genérico";
    }

    ui->checkTolerant->setEnabled(applies);
    ui->checkTolerant->setText("Tolerancia a daño interno (descarta lo roto y congela el hueco)" + why);
    ui->checkTolerantDeep->setEnabled(applies && ui->checkTolerant->isChecked());

    ui->txtCommandPreview->setPlainText(buildCommandPreview());
}

void MainWindow::modeChanged(int index)
{
    const Mode mode = static_cast<Mode>(index);

    // Los modos nuevos reutilizan los tres campos de ruta con otro significado, asi que
    // aqui se decide cual de ellos aplica en cada uno. La regla, dicha una sola vez:
    //   'reference' es el SEGUNDO camino (mapa del clonado, o carpeta de videos sanos)
    //   'output'    solo aparece donde de verdad se escribe algo
    const bool isRepair = (mode == ModeRepair);
    const bool isProfile = (mode == ModeProfile);
    const bool isCheck = (mode == ModeCheck);
    const bool isPlan = (mode == ModePlan);
    // Ni el censo, ni comprobar un clip, ni crear un perfil necesitan un segundo camino.
    const bool needsReference = (mode != ModeScan && mode != ModeProfile && !isCheck);
    // Donde NO se escribe nada: censo, plan y comprobar. Ahi un destino solo confunde.
    // '-fs-names' escribe su CSV al lado de la imagen, no en un destino que se elija:
    // el fichero tiene que quedarse pegado a la imagen para que '-extract' lo encuentre solo.
    const bool needsOutput = (mode != ModeScan && !isPlan && !isCheck && mode != ModeFsNames);

    ui->labelRefSource->setVisible(isRepair);
    ui->comboRefSource->setVisible(isRepair);
    ui->labelReference->setEnabled(needsReference);
    ui->editReferencePath->setEnabled(needsReference);
    ui->btnBrowseReference->setEnabled(needsReference);
    ui->labelReference->setVisible(needsReference);
    ui->editReferencePath->setVisible(needsReference);
    ui->btnBrowseReference->setVisible(needsReference);

    ui->labelOutput->setVisible(needsOutput);
    ui->editOutputPath->setVisible(needsOutput);
    ui->btnBrowseOutput->setVisible(needsOutput);

    // Las dos casillas nuevas solo donde significan algo. Enseñar una opcion que no aplica
    // es peor que no tenerla: invita a marcarla y a creer que hizo efecto.
    ui->checkDryRun->setVisible(mode == ModeExtract);
    // 'checkFullCheck' se reutiliza en '-extract' con otro significado, igual que se
    // reutilizan los campos de ruta: anadir una casilla nueva cambia el diseno de la ventana
    // y quien programa esto no puede VERLA. El texto lo pone modeChanged().
    ui->checkFullCheck->setVisible(isCheck || mode == ModeExtract);

    // DEUDA 2, ARREGLADA. 'engineMatters' no incluia ModeScan, asi que en Escanear el
    // desplegable quedaba DESACTIVADO pero conservaba —y obedecia— el valor que el usuario
    // hubiera dejado en otro modo: si venias de Reparar con 'Sony XAVC', el censo corria una
    // sola familia y no habia forma de cambiarlo ni aviso de que estuviera pasando. Ahora se
    // deja tocar, que es lo unico que no puede ser: desactivado y mandando.
    const bool engineMatters = (mode == ModeCarve)
        || (mode == ModeScan)
        || (isRepair && currentRefSource() == RefFile);
    const bool engineShown = (mode == ModeRepair || mode == ModeScan || mode == ModeCarve);
    ui->labelEngine->setVisible(engineShown);
    ui->comboEngine->setVisible(engineShown);
    ui->labelEngine->setEnabled(engineMatters);
    ui->comboEngine->setEnabled(engineMatters);
    ui->labelDetected->setVisible(isRepair);

    const bool tolApplies = (mode == ModeRepair || mode == ModeCarve);
    ui->checkTolerant->setVisible(tolApplies);
    ui->checkTolerantDeep->setVisible(tolApplies);
    // el estado activado/desactivado lo decide optionsChanged(), que sabe si el motor
    // efectivo es el generico (el unico donde la tolerancia existe)

    switch (mode) {
    case ModeRepair:
        ui->labelDamaged->setText("Vídeo dañado (.mp4, .mov, .rsv, .ts, .m2ts…)");
        ui->btnStart->setText("Reparar");
        ui->labelActionDescription->setText(
            "Repara un vídeo dañado. El formato se detecta solo; la referencia puede ser un "
            "clip sano de la misma cámara o una biblioteca de perfiles, que elige por ti.");
        break;
    case ModeScan:
        ui->labelDamaged->setText("Imagen de disco o blob crudo (.bin, .img, .dd…)");
        ui->btnStart->setText("Escanear imagen");
        ui->labelActionDescription->setText(
            "Recorre una imagen cruda buscando grabaciones supervivientes de las tres "
            "familias (Sony, MPEG-TS y MP4 genérico). No necesita referencia.");
        break;
    case ModeCarve:
        ui->labelDamaged->setText("Imagen de disco o blob crudo (.bin, .img, .dd…)");
        ui->btnStart->setText("Rescatar todos los clips");
        ui->labelActionDescription->setText(
            "Reconstruye cada grabación encontrada como un MP4 propio. Elige antes la familia "
            "de formato: escanea primero si no sabes cuál hay en la imagen.");
        break;
    case ModeProfile:
        ui->labelDamaged->setText("Vídeo SANO del que sacar el perfil");
        ui->btnStart->setText("Crear perfil");
        ui->labelActionDescription->setText(
            "Crea un perfil reutilizable de esta cámara y modo: un MP4 corto que sirve de "
            "referencia para reparar otros vídeos suyos. Se comprueba al crearlo y se dice "
            "si reproduce el resultado del fichero completo.");
        break;

    case ModeExtract:
        ui->labelDamaged->setText("Imagen de disco ya escaneada (.img, .dd…)");
        ui->labelReference->setText("Mapa del clonado (opcional: mide el daño real)");
        ui->labelOutput->setText("Dónde dejar los vídeos");
        ui->btnStart->setText("Sacar los vídeos");
        // La casilla que en «¿Este vídeo está bien?» pide la comprobación larga, aquí pide
        // el nombre original. El mapa NO se escribe a mano: si '-fs-names' lo dejó al lado
        // de la imagen, el motor lo encuentra solo.
        ui->checkFullCheck->setText(
            "Ponerles el NOMBRE ORIGINAL de la cámara (hazlo antes con «Recuperar los "
            "NOMBRES originales del disco»)");
        ui->labelActionDescription->setText(
            "Convierte una imagen ya escaneada en una biblioteca con nombres de verdad: "
            "fecha, cámara y resolución de cada clip, leídas de dentro del propio vídeo. "
            "Necesita el censo hecho antes (modo Escanear). Marca «ensayo» para ver qué "
            "escribiría sin escribir nada — pero ojo, el ensayo sí deja un CSV con el plan. "
            "A cada vídeo se le pone además su FECHA de grabación, para que la carpeta se "
            "ordene como se ordenaba en la cámara.");
        break;
    case ModeFsNames:
        ui->labelDamaged->setText("Imagen de disco o disco crudo (.img, .dd…)");
        ui->labelReference->setText("Dónde está el principio del disco (si va aparte)");
        ui->btnStart->setText("Recuperar los nombres");
        ui->labelActionDescription->setText(
            "Los nombres originales NO están dentro del vídeo: ni Sony ni Canon guardan cómo "
            "se llamaba su propio fichero. Están en las entradas de directorio del disco, que "
            "siguen escritas aunque se haya borrado o formateado. Esto las busca una a una y "
            "deja al lado de la imagen un CSV con el nombre, la fecha y la posición de cada "
            "una — y eso es lo que convierte «c0909» (que es un número de orden, no de la "
            "cámara) en «C0415.MP4» con su fecha de verdad. Léelo entero: tarda lo que tarde "
            "en leerse el disco.");
        break;
    case ModeVerify:
        ui->labelDamaged->setText("Imagen de disco (para encontrar su censo)");
        ui->labelReference->setText("Mapa del clonado (opcional)");
        ui->labelOutput->setText("Carpeta con los vídeos ya extraídos");
        ui->btnStart->setText("Comprobar que está todo");
        ui->labelActionDescription->setText(
            "Compara lo extraído contra el censo POR TAMAÑO, no por presencia: una escritura "
            "que falla a medias deja un fichero con el nombre correcto y la mitad de los "
            "bytes, y contar ficheros diría que está todo bien.");
        break;
    case ModeRefAuto:
        ui->labelDamaged->setText("Vídeo dañado");
        ui->labelReference->setText("Carpeta con vídeos SANOS donde buscar la referencia");
        ui->labelOutput->setText("Dónde dejar el resultado");
        ui->btnStart->setText("Buscar referencia y reparar");
        ui->labelActionDescription->setText(
            "Prueba los vídeos sanos de esa carpeta como referencia, se queda con el que más "
            "fotogramas recupera, repara con él y se autocomprueba. Cuando la huella no "
            "distingue, intenta la reparación en seco y cuenta: es la única prueba que no se "
            "puede falsear. Si ninguno sirve, lo dice en vez de usar el menos malo.");
        break;
    case ModePlan:
        ui->labelDamaged->setText("Imagen de disco ya escaneada");
        ui->labelReference->setText("Mapa del clonado (opcional)");
        ui->btnStart->setText("Calcular el plan");
        ui->labelActionDescription->setText(
            "Dice qué merece la pena volver a leer del disco moribundo y en qué orden, "
            "ordenando por cuánto VÍDEO desbloquea cada zona y no por bytes pendientes. "
            "No escribe nada: solo calcula y te da los comandos.");
        break;
    case ModeAvcRebuild:
        ui->labelDamaged->setText("Vídeo H.264 sin índice (.mov, .mp4)");
        ui->labelReference->setText("Clip SANO de la misma cámara y modo");
        ui->labelOutput->setText("Dónde dejar el resultado");
        ui->btnStart->setText("Rescatar leyendo los fotogramas");
        ui->labelActionDescription->setText(
            "Para vídeos donde reparar normal no saca casi nada. En vez de adivinar dónde "
            "empieza cada fotograma con las estadísticas de la referencia, los BUSCA dentro "
            "del propio archivo. Medido sobre un clip real: de 2,2 MB a 1.767 MB.\n\n"
            "OJO: solo recupera el VÍDEO, no el audio. Y la referencia tiene que ser H.264 "
            "de la misma cámara y resolución: con otra saldría gris.");
        break;
    case ModeCheck:
        ui->labelDamaged->setText("Vídeo que quieres comprobar");
        ui->btnStart->setText("Comprobar");
        // La casilla vuelve a su texto: '-extract' se la lleva prestada.
        ui->checkFullCheck->setText(
            "Comprobar el vídeo ENTERO (lento, pero ve el daño de en medio)");
        ui->labelActionDescription->setText(
            "Responde «¿este vídeo está bien?» sin tocarlo: si abre, cuántos fotogramas "
            "tiene y si decodifica limpio. La comprobación rápida mira una muestra del "
            "principio; marca la casilla para decodificarlo entero, que es lo único que ve "
            "el daño que está EN MEDIO.");
        break;
    }

    optionsChanged();
    detectFormat();
}

void MainWindow::detectFormat()
{
    if (currentMode() != ModeRepair) {
        ui->labelDetected->clear();
        return;
    }
    const QString path = ui->editDamagedPath->text();
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        ui->labelDetected->clear();
        return;
    }
    if (detectedFor_ == path)
        return;                       // ya detectado, no repetir
    if (detect_->state() != QProcess::NotRunning) {
        // Hay una deteccion del fichero ANTERIOR en vuelo. Se mata, pero su señal
        // finished() llegara igual: detectPath_ es lo que permite descartarla en vez
        // de estampar el fichero nuevo con la huella del viejo (carrera confirmada
        // por la auditoria 08-08: la huella vieja quedaba pegada y el fichero nuevo
        // no se re-detectaba nunca, porque detectedFor_ == path cortocircuitaba).
        detect_->kill();
        detect_->waitForFinished(200);
    }

    if (!QFileInfo::exists(buildProgram())) {
        ui->labelDetected->setText("No se encontró untrunc.exe junto a la interfaz — sin detección.");
        return;
    }

    ui->labelDetected->setText("Detectando el formato…");
    detectPath_ = path;
    detect_->setProgram(buildProgram());
    detect_->setArguments(QStringList() << "-n" << "-fingerprint" << path);
    detect_->setProcessChannelMode(QProcess::MergedChannels);
    detect_->start();
}

void MainWindow::handleDetectFinished(int, QProcess::ExitStatus exitStatus)
{
    const QString out = QString::fromLocal8Bit(detect_->readAll());
    // La huella corresponde al fichero PARA el que se lanzo (detectPath_), no al que
    // haya ahora en el campo: sin esto, cambiar de fichero durante la deteccion
    // estampaba el nuevo con la huella del viejo — y de forma pegajosa.
    detectedFor_ = detectPath_;
    detectedEngine_ = EngineAuto;
    const QString current = ui->editDamagedPath->text();
    if (exitStatus != QProcess::NormalExit || current != detectPath_) {
        // deteccion matada u obsoleta: invalidar y, si el campo ya apunta a otro
        // fichero, relanzar para ese
        detectedFor_.clear();
        if (current != detectPath_)
            detectFormat();
        return;
    }

    QString container, video, audio, modo;
    for (const QString &raw : out.split('\n')) {
        // El motor antepone "Info: " a cada linea, asi que hay que quitarlo ANTES de
        // partir por el ':' del campo — si no, "Info:   video : hevc..." se corta por el
        // primer dos puntos y el valor que se saca es la propia etiqueta.
        QString line = raw.trimmed();
        if (line.startsWith("Info:"))
            line = line.mid(5).trimmed();
        const int colon = line.indexOf(':');
        if (colon < 0)
            continue;
        const QString field = line.left(colon).trimmed();
        const QString value = line.mid(colon + 1).trimmed();

        if (field == "contenedor")       container = value;
        else if (field == "video")       video = value;
        else if (field == "audio")       audio = value;
        else if (field.startsWith("modo")) modo = value;
    }

    if (container.contains("sony")) detectedEngine_ = EngineSony;
    else if (container.contains("mpeg-ts")) detectedEngine_ = EngineTs;
    else if (container.contains("iso-bmff")) detectedEngine_ = EngineGeneric;
    if (out.contains("'XAVC'")) detectedEngine_ = EngineSony;

    QString label;
    switch (detectedEngine_) {
    case EngineSony:    label = "Sony XAVC"; break;
    case EngineTs:      label = "MPEG-TS / AVCHD"; break;
    case EngineGeneric: label = "MP4 / MOV genérico"; break;
    default:            label.clear(); break;
    }

    if (label.isEmpty()) {
        // Pasa de verdad y hay que decirlo: en un MP4 'hvc1' los parametros del codec
        // viven SOLO en el moov, asi que si el moov se perdio el fichero no se puede
        // identificar por su video. No se adivina: se pide al usuario que elija.
        ui->labelDetected->setText(
            "<b>No se pudo identificar el formato</b> (sin índice y sin datos reconocibles). "
            "Elige el motor a mano.");
    } else {
        QStringList bits;
        bits << QString("<b>Detectado: %1</b>").arg(label);
        if (!video.isEmpty()) bits << video;
        if (!audio.isEmpty() && !audio.contains("desconocido")) bits << QString("audio %1").arg(audio);
        if (!modo.isEmpty()) bits << QString("modo %1").arg(modo);
        ui->labelDetected->setText(bits.join(" · "));
    }
    // saber ya el formato cambia si la tolerancia aplica o no
    optionsChanged();
}

void MainWindow::browseReference()
{
    // Este campo es "el segundo camino" y NO significa lo mismo en todos los modos. Si el
    // dialogo no cambia con el modo, hay campos que sencillamente no se pueden rellenar:
    // un selector de ficheros no deja elegir una carpeta, y quien busca una carpeta con
    // 559 videos sanos se queda mirando la pantalla.
    const Mode mode = currentMode();

    const bool wantsFolder = (mode == ModeRefAuto)
        || (mode == ModeRepair && currentRefSource() == RefLibrary);
    if (wantsFolder) {
        const QString title = (mode == ModeRefAuto)
            ? "Carpeta con vídeos SANOS donde buscar la referencia"
            : "Seleccionar la carpeta con los perfiles de cámara";
        const QString dir = QFileDialog::getExistingDirectory(
            this, title, ui->editReferencePath->text());
        if (!dir.isEmpty())
            ui->editReferencePath->setText(dir);
        return;
    }

    // En los modos que trabajan sobre una imagen, este campo es el MAPA DEL CLONADO: un
    // .txt, no un vídeo. Con el filtro de vídeos no aparecería en la lista.
    if (mode == ModeExtract || mode == ModeVerify || mode == ModePlan) {
        const QString sugerido = ui->editDamagedPath->text().trimmed().isEmpty()
            ? QString() : ui->editDamagedPath->text().trimmed() + ".mapa.txt";
        const QString path = QFileDialog::getOpenFileName(
            this, "Seleccionar el mapa del clonado (opcional)", sugerido,
            "Mapa del clonado (*.txt *.mapa.txt);;Todos los archivos (*.*)");
        if (!path.isEmpty())
            ui->editReferencePath->setText(path);
        return;
    }

    const QString path = QFileDialog::getOpenFileName(
        this,
        "Seleccionar archivo de referencia (clip sano de la misma cámara)",
        QString(),
        "Videos (*.mp4 *.MP4 *.mov *.MOV);;Todos los archivos (*.*)");

    if (!path.isEmpty())
        ui->editReferencePath->setText(path);
}

void MainWindow::browseDamaged()
{
    QString filter, title;
    switch (currentMode()) {
    case ModeRepair:
        title = "Seleccionar el vídeo dañado";
        filter = "Vídeos (*.mp4 *.MP4 *.mov *.MOV *.rsv *.RSV *.ts *.TS *.m2ts *.M2TS *.mts *.MTS)"
                 ";;Todos los archivos (*.*)";
        break;
    case ModeProfile:
        title = "Seleccionar un vídeo SANO de esa cámara";
        filter = "Vídeos (*.mp4 *.MP4 *.mov *.MOV);;Todos los archivos (*.*)";
        break;
    case ModeRefAuto:
        title = "Seleccionar el vídeo dañado";
        filter = "Vídeos (*.mp4 *.MP4 *.mov *.MOV *.rsv *.RSV);;Todos los archivos (*.*)";
        break;
    case ModeCheck:
        title = "Seleccionar el vídeo que quieres comprobar";
        filter = "Vídeos (*.mp4 *.MP4 *.mov *.MOV *.ts *.TS *.m2ts *.M2TS);;Todos los archivos (*.*)";
        break;
    case ModeAvcRebuild:
        title = "Seleccionar el vídeo H.264 sin índice";
        filter = "Vídeos (*.mov *.MOV *.mp4 *.MP4);;Todos los archivos (*.*)";
        break;
    default:
        title = "Seleccionar imagen o blob";
        filter = "Imágenes de disco (*.bin *.img *.dd *.raw);;Todos los archivos (*.*)";
        break;
    }

    const QString path = QFileDialog::getOpenFileName(this, title, QString(), filter);
    if (!path.isEmpty())
        ui->editDamagedPath->setText(path);
}

void MainWindow::browseOutput()
{
    const QString path = QFileDialog::getExistingDirectory(
        this,
        "Seleccionar carpeta de salida",
        ui->editOutputPath->text());

    if (!path.isEmpty())
        ui->editOutputPath->setText(path);
}

QString MainWindow::buildProgram() const
{
    return QCoreApplication::applicationDirPath() + "/untrunc.exe";
}

QStringList MainWindow::buildArguments() const
{
    QStringList args;
    args << "-n";

    if (ui->checkVerbose->isChecked())
        args << "-vv";

    switch (currentMode()) {
    case ModeRepair: {
        if (currentRefSource() == RefLibrary) {
            // '-profile-repair' elige el perfil Y el camino de reparacion segun la
            // huella, asi que aqui no hay nada mas que decidir.
            if (ui->checkTolerant->isChecked()) {
                args << "-s";
                args << (ui->checkTolerantDeep->isChecked() ? "-tolerant-deep" : "-tolerant");
            }
            args << "-dst" << ui->editOutputPath->text();
            args << "-profile-repair";
            args << ui->editReferencePath->text();   // aqui es la CARPETA de perfiles
            args << ui->editDamagedPath->text();
            break;
        }
        switch (effectiveEngine()) {
        case EngineSony:
            args << "-rsv-ben";
            break;
        case EngineTs:
            args << "-ts-repair";
            break;
        default:
            // Camino clasico. '-s' es lo que le permite saltarse las zonas ilegibles, y
            // sin el la tolerancia apenas tiene material sobre el que trabajar.
            if (ui->checkTolerant->isChecked()) {
                args << "-s";
                args << (ui->checkTolerantDeep->isChecked() ? "-tolerant-deep" : "-tolerant");
            }
            break;
        }
        args << "-dst" << ui->editOutputPath->text();
        args << ui->editReferencePath->text();
        args << ui->editDamagedPath->text();
        break;
    }
    case ModeScan:
        // DEUDA 1, ARREGLADA. Aqui decia 'effectiveEngine()' y eso hacia que la interfaz
        // MINTIERA: sin deteccion, effectiveEngine() cae a EngineGeneric y la vista previa
        // pintaba '-mp4-scan', mientras startRepair() con 'Automático' arranca la cola por
        // '-rsv-scan'. Quien copiaba el comando se llevaba una familia sola, y ademas la
        // equivocada. Ahora manda lo que el usuario eligio de verdad.
        //
        // Con 'Automático' se pasan las TRES familias, que es lo que promete el texto de la
        // pantalla; buildScanRuns() las devuelve todas y la vista previa las enseña todas.
        switch (currentEngine()) {
        case EngineSony:    args << "-rsv-scan"; break;
        case EngineTs:      args << "-ts-scan"; break;
        case EngineGeneric: args << "-mp4-scan"; break;
        default:            args << "-rsv-scan"; break;   // Auto: la primera de las tres
        }
        args << ui->editDamagedPath->text();
        break;
    case ModeCarve:
        switch (currentEngine()) {
        case EngineTs:      args << "-ts-carve"; break;
        case EngineGeneric: args << "-mp4-carve"; break;
        default:            args << "-rsv-carve"; break;
        }
        if (currentEngine() == EngineGeneric && ui->checkTolerant->isChecked()) {
            args << "-s";
            args << (ui->checkTolerantDeep->isChecked() ? "-tolerant-deep" : "-tolerant");
        }
        args << "-dst" << ui->editOutputPath->text();
        args << ui->editReferencePath->text();
        args << ui->editDamagedPath->text();
        break;
    case ModeProfile:
        args << "-profile-save";
        args << ui->editDamagedPath->text();
        break;

    // --- v0.4 -----------------------------------------------------------------------
    //
    // Los modos nuevos REUTILIZAN los tres campos de ruta que ya existen, relabelados por
    // modeChanged(). Se hizo asi a proposito y no por pereza: anadir filas nuevas cambia
    // el diseno de la ventana, y quien programa esto no puede VERLA. Reutilizar lo que ya
    // esta colocado deja el aspecto intacto y hace que todo el cambio sea verificable por
    // el comando que genera, que si se puede comparar.
    //
    //   editDamagedPath  -> la imagen, la carpeta o el fichero sobre el que se actua
    //   editReferencePath-> el segundo camino: mapa del clonado, o carpeta de sanos
    //   editOutputPath   -> el destino, donde lo haya

    case ModeExtract: {
        args << "-extract";
        // El ensayo va DELANTE del destino a proposito, para que se lea antes en la vista
        // previa: es la diferencia entre "esto escribe cientos de GB" y "esto no".
        if (ui->checkDryRun->isChecked()) args << "-dry-run";
        // El nombre original. No hace falta pasar el mapa: si '-fs-names' lo dejo al lado de
        // la imagen, el motor lo encuentra solo. Y si no hay mapa, el motor avisa y sale con
        // los nombres descriptivos en vez de inventarse un numero de camara.
        if (ui->checkFullCheck->isChecked()) args << "-names-original";
        args << "-dst" << ui->editOutputPath->text();
        const QString mapa = ui->editReferencePath->text().trimmed();
        if (!mapa.isEmpty()) args << "-damage-map" << mapa;
        args << ui->editDamagedPath->text();
        break;
    }
    case ModeFsNames: {
        // Los flags con argumento van SIEMPRE antes del posicional: detras, el motor
        // imprime el uso entero y no dice por que (trampa 116). Aqui no puede pasar porque
        // el orden lo pone el programa, pero se deja escrito por si alguien copia el
        // comando de la vista previa y lo reordena.
        const QString inicio = ui->editReferencePath->text().trimmed();
        if (!inicio.isEmpty()) args << "-fs-geom" << inicio;
        args << "-fs-names" << ui->editDamagedPath->text();
        break;
    }
    case ModeVerify:
        args << "-verify";
        args << "-dst" << ui->editOutputPath->text();
        args << ui->editDamagedPath->text();
        break;
    case ModeRefAuto:
        // '-repair-auto' es '-ref-auto' + reparar con el ganador + autocomprobarse. Se
        // expone el que hace el trabajo entero; el que solo lista queda para la consola.
        args << "-repair-auto";
        args << "-dst" << ui->editOutputPath->text();
        args << ui->editReferencePath->text();   // la CARPETA de videos sanos
        args << ui->editDamagedPath->text();
        break;
    case ModePlan: {
        args << "-recovery-plan";
        const QString mapa = ui->editReferencePath->text().trimmed();
        if (!mapa.isEmpty()) args << "-damage-map" << mapa;
        args << ui->editDamagedPath->text();
        break;
    }
    case ModeCheck:
        args << (ui->checkFullCheck->isChecked() ? "-check-full" : "-check");
        args << ui->editDamagedPath->text();
        break;
    case ModeAvcRebuild:
        args << "-avc-rebuild";
        args << "-dst" << ui->editOutputPath->text();
        args << ui->editReferencePath->text();   // el clip SANO de la misma camara
        args << ui->editDamagedPath->text();
        break;
    }

    return args;
}

// Las llamadas del modo Escanear. Con 'Automático' son TRES —una por familia— porque el
// censo es barato y el usuario no tiene por que saber de antemano que hay dentro de la
// imagen. Existe como funcion propia para que la vista previa y la ejecucion salgan del
// MISMO sitio: cuando eran dos caminos distintos, discrepaban (deuda 1).
QList<QStringList> MainWindow::buildScanRuns() const
{
    QList<QStringList> runs;
    const QString img = ui->editDamagedPath->text();
    const bool verbose = ui->checkVerbose->isChecked();

    auto one = [&](const QString& flag) {
        QStringList a;
        a << "-n";
        if (verbose) a << "-vv";
        a << flag << img;
        return a;
    };

    switch (currentEngine()) {
    case EngineSony:    runs << one("-rsv-scan"); break;
    case EngineTs:      runs << one("-ts-scan"); break;
    case EngineGeneric: runs << one("-mp4-scan"); break;
    default:
        runs << one("-rsv-scan") << one("-ts-scan") << one("-mp4-scan");
        break;
    }
    return runs;
}

QString MainWindow::buildCommandPreview() const
{
    auto oneLine = [](const QStringList &args) {
        QStringList parts;
        parts << "untrunc.exe";
        for (const QString &arg : args) {
            if (arg.contains(' '))
                parts << QString("\"%1\"").arg(arg);
            else
                parts << arg;
        }
        return parts.join(' ');
    };

    // En Escanear con 'Automático' se ejecutan TRES comandos, asi que se enseñan los tres.
    // Enseñar solo el primero era la mitad de la mentira: quien copiaba el comando y lo
    // pegaba en una consola se llevaba una sola familia sin enterarse.
    if (currentMode() == ModeScan) {
        QStringList lines;
        for (const QStringList &run : buildScanRuns()) lines << oneLine(run);
        return lines.join('\n');
    }

    return oneLine(buildArguments());
}

void MainWindow::setRunningState(bool running)
{
    ui->btnStart->setEnabled(!running);
    ui->comboMode->setEnabled(!running);
    ui->btnBrowseReference->setEnabled(!running && currentMode() != ModeScan
                                       && currentMode() != ModeProfile);
    ui->btnBrowseDamaged->setEnabled(!running);
    ui->btnBrowseOutput->setEnabled(!running);
    ui->comboEngine->setEnabled(!running && ui->comboEngine->isVisible()
                                && (currentMode() == ModeCarve
                                    || (currentMode() == ModeRepair && currentRefSource() == RefFile)));
    ui->comboRefSource->setEnabled(!running && currentMode() == ModeRepair);
    ui->checkVerbose->setEnabled(!running);
    if (running) {
        ui->checkTolerant->setEnabled(false);
        ui->checkTolerantDeep->setEnabled(false);
    } else {
        optionsChanged();   // devuelve a las casillas el estado que les toca por motor
    }

    if (!running)
        ui->progressRepair->setValue(100);
}

void MainWindow::appendLog(const QString &line)
{
    const QString timestamp = QDateTime::currentDateTime().toString("[hh:mm:ss] ");
    ui->txtLog->appendPlainText(timestamp + line);

    QTextCursor cursor = ui->txtLog->textCursor();
    cursor.movePosition(QTextCursor::End);
    ui->txtLog->setTextCursor(cursor);
}

void MainWindow::startRepair()
{
    const QString reference = ui->editReferencePath->text().trimmed();
    const QString damaged = ui->editDamagedPath->text().trimmed();
    const QString outputDir = ui->editOutputPath->text().trimmed();
    const Mode mode = currentMode();

    const bool needsRef = (mode == ModeRepair || mode == ModeCarve || mode == ModeRefAuto
                           || mode == ModeAvcRebuild);
    const bool needsOut = (mode == ModeRepair || mode == ModeCarve || mode == ModeRefAuto
                           || mode == ModeAvcRebuild
                           || mode == ModeExtract || mode == ModeVerify);

    if (damaged.isEmpty()) {
        QMessageBox::warning(this, "Datos incompletos", "Debes seleccionar el archivo o imagen de entrada.");
        return;
    }
    if (needsRef && reference.isEmpty()) {
        QMessageBox::warning(this, "Datos incompletos",
                             (mode == ModeRepair && currentRefSource() == RefLibrary)
                                 ? "Elige la carpeta que contiene los perfiles de cámara."
                                 : "Este modo necesita un clip de referencia sano de la misma cámara.");
        return;
    }
    if (needsOut && outputDir.isEmpty()) {
        QMessageBox::warning(this, "Datos incompletos", "Debes seleccionar la carpeta de salida.");
        return;
    }
    if (mode == ModeCarve && currentEngine() == EngineAuto) {
        // Una imagen de disco no tiene "un formato" que detectar: puede contener
        // grabaciones de cualquier familia. Dejar 'Automático' aquí significaría elegir
        // Sony a escondidas, así que se pide que lo diga el usuario.
        QMessageBox::information(this, "Elige la familia de formato",
            "Para rescatar una imagen completa hay que decir de qué familia son las "
            "grabaciones (Sony XAVC, MPEG-TS o MP4 genérico).\n\nSi no lo sabes, usa antes "
            "«Escanear imagen»: recorre las tres y te dice qué hay dentro.");
        return;
    }
    if (mode == ModeRepair && currentEngine() == EngineAuto
        && detectedEngine_ == EngineAuto && currentRefSource() == RefFile) {
        // No se pudo identificar el fichero (pasa con un MP4 'hvc1' sin moov: los
        // parametros del codec vivian ahi). Antes de tirar por el camino generico y que
        // el resultado sea flojo sin explicacion, se dice y se deja decidir.
        const auto answer = QMessageBox::question(this, "Formato sin identificar",
            "No se pudo identificar el formato de este archivo, así que se usará el motor "
            "genérico.\n\nSi sabes que viene de una Sony (XAVC) o es MPEG-TS, cancela y "
            "elígelo a mano en «Motor de reparación».\n\n¿Seguir con el genérico?",
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes)
            return;
    }

    // Los modos que trabajan sobre una imagen ya censada necesitan el censo GENERICO
    // (<imagen>.mp4map.json) y no el de Sony. Si falta, el motor aborta con un mensaje
    // correcto pero que no ayuda; aqui se puede ofrecer la salida, que es escanear.
    //
    // La distincion importa y cuesta verla: '-extract' y '-verify' consumen el censo de
    // '-mp4-scan'. Llegar aqui con un '.clipmap.json' de Sony al lado da la sensacion de
    // que ya se escaneo, y no sirve.
    if (mode == ModeExtract || mode == ModeVerify || mode == ModePlan) {
        const QString censo = damaged + ".mp4map.json";
        if (!QFileInfo::exists(censo)) {
            const auto answer = QMessageBox::question(this, "Falta el censo",
                "Este modo trabaja sobre el censo de la imagen, y no lo encuentro:\n\n" + censo +
                "\n\nEl censo se hace una vez y se reutiliza. ¿Quieres escanear la imagen ahora?"
                "\n\n(Ojo: hace falta el censo de MP4/MOV genérico. Si solo escaneaste la "
                "familia Sony, ese no vale para esto.)",
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);
            if (answer != QMessageBox::Yes) return;
            ui->comboMode->setCurrentIndex(ModeScan);
            ui->comboEngine->setCurrentIndex(EngineGeneric);
            appendLog("Falta el censo: se cambia a «Escanear» con MP4/MOV genérico. "
                      "Cuando termine, vuelve a este modo.");
            return;
        }
    }
    // El mapa del clonado es opcional en todos los sitios donde aparece, pero si lo
    // escribes mal no se avisa por ningun lado: el motor sigue y mide el dano sobre el
    // rango entero, que es peor y no lo dice.
    if ((mode == ModeExtract || mode == ModePlan) && !reference.isEmpty()
        && !QFileInfo::exists(reference)) {
        QMessageBox::warning(this, "No encuentro el mapa del clonado",
            "Pusiste un mapa del clonado que no existe:\n\n" + reference +
            "\n\nDéjalo vacío si no lo tienes. Con mapa se mide el daño real de cada clip; "
            "sin él, se mide sobre el rango entero y sale peor de lo que es.");
        return;
    }

    // Sacar los videos DE VERDAD (sin ensayo) es la accion mas peligrosa de toda la
    // herramienta: escribe cientos de GB en discos que no son suyos, y eso no se deshace.
    // No hace falta inventarse el aviso — el ensayo ya dejo el plan calculado por el propio
    // motor en un CSV al lado de la imagen. Se lee de ahi y se enseña con la cifra dentro.
    if (mode == ModeExtract && !ui->checkDryRun->isChecked()) {
        const QString csv = damaged + ".extract.csv";
        const ExtractPlan plan = readExtractPlan(csv);
        if (!plan.ok()) {
            QMessageBox::information(this, "Haz primero el ensayo",
                "Antes de escribir nada conviene ver qué se va a escribir.\n\n"
                "Marca «Solo enseñar el plan» y pulsa el botón: el motor calcula el plan "
                "en un momento y lo deja al lado de la imagen. Luego desmárcalo y aquí te "
                "enseño el resumen antes de tocar el disco."
                + (plan.error.isEmpty() ? QString() : "\n\n(" + plan.error + ")"));
            return;
        }
        // Si NO cabe ningun video, esto no es una confirmacion: no hay nada que confirmar.
        // Ofrecer un boton de aceptar cuyo texto dice "Nada que extraer" y que al pulsarlo
        // extrae igual es exactamente la clase de mentira que este proyecto persigue, y sobre
        // la accion mas peligrosa que tiene. Se informa y se sale, sin puerta que empujar.
        if (plan.extractable() <= 0) {
            QMessageBox::information(this, "No cabe ningún vídeo",
                plan.confirmLabel() + "\n\n" + plan.summaryLines().join('\n') +
                "\n\nDestino: " + outputDir +
                "\n\nCambia la carpeta de salida (o libera espacio) y vuelve a hacer el ensayo: "
                "el plan se calcula con el espacio libre del momento, así que hay que rehacerlo "
                "para que la cifra valga.");
            return;
        }
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle("Confirmar la extracción");
        box.setText(plan.confirmLabel());
        box.setInformativeText(plan.summaryLines().join('\n') +
            "\n\nDestino: " + outputDir +
            "\n\nEsto escribe en disco y no se deshace.");
        // El boton lleva la cifra dentro a proposito: un "Aceptar" pelado no informa de nada,
        // y aqui la diferencia entre aceptar 8 clips y aceptar 538 GB es todo.
        QAbstractButton *go = box.addButton(plan.confirmLabel(), QMessageBox::AcceptRole);
        QAbstractButton *no = box.addButton("Cancelar", QMessageBox::RejectRole);
        // 'Cancelar' es el boton por defecto: si alguien pulsa Intro sin leer, no escribe.
        box.setEscapeButton(no);
        box.exec();
        if (box.clickedButton() != go) return;
    }

    const QString program = buildProgram();
    if (!QFileInfo::exists(program)) {
        QMessageBox::critical(this, "untrunc.exe no encontrado",
                              "No se encontró untrunc.exe junto a la interfaz. Colócalo en la misma carpeta que esta aplicación.");
        return;
    }

    if (needsOut)
        QDir().mkpath(outputDir);

    ui->txtLog->clear();
    clearTimelines();
    ui->txtCommandPreview->setPlainText(buildCommandPreview());
    ui->labelStatus->setText("Procesando...");
    ui->progressRepair->setRange(0, 0);
    processStart_ = QDateTime::currentDateTime();

    // El censo con motor 'Automático' recorre la imagen con las TRES familias, una tras
    // otra: es barato, no necesita referencia, y evita que el usuario tenga que acertar
    // de antemano qué grabó la cámara que perdió esa tarjeta.
    pendingRuns_.clear();
    if (mode == ModeScan) {
        // Sale de buildScanRuns(), el MISMO sitio del que sale la vista previa. Antes esta
        // cola se construia aqui a mano y la vista previa por otro lado, y por eso podian
        // decir cosas distintas — que es exactamente lo que pasaba.
        pendingRuns_ = buildScanRuns();
        if (pendingRuns_.size() > 1)
            appendLog("Censo con las tres familias: Sony, MPEG-TS y MP4 genérico.");
    } else {
        pendingRuns_ << buildArguments();
    }

    process->setProgram(program);
    // El directorio de trabajo debe EXISTIR o QProcess ni arranca. En los modos sin
    // salida (escanear) la carpeta por defecto (Documentos/UntruncOutput) puede no
    // existir todavia en una instalacion nueva — se cae al directorio del fichero.
    QString wd = outputDir;
    if (wd.isEmpty() || !QFileInfo::exists(wd))
        wd = QFileInfo(damaged).absolutePath();
    process->setWorkingDirectory(wd);
    setRunningState(true);
    startNextRun();
}

void MainWindow::startNextRun()
{
    if (pendingRuns_.isEmpty())
        return;

    const QStringList args = pendingRuns_.takeFirst();
    QStringList shown;
    for (const QString &a : args)
        shown << (a.contains(' ') ? QString("\"%1\"").arg(a) : a);
    appendLog(QString("Comando: untrunc.exe %1").arg(shown.join(' ')));

    process->setArguments(args);
    process->start();

    if (!process->waitForStarted(3000)) {
        pendingRuns_.clear();
        QMessageBox::critical(this, "No se pudo iniciar el proceso",
                              "La interfaz no pudo lanzar untrunc.exe.");
        ui->labelStatus->setText("Error al iniciar");
        ui->progressRepair->setRange(0, 100);
        ui->progressRepair->setValue(0);
        setRunningState(false);
    }
}

void MainWindow::handleProcessOutput()
{
    const QByteArray stdOut = process->readAllStandardOutput();
    const QByteArray stdErr = process->readAllStandardError();

    if (!stdOut.isEmpty()) {
        const QString text = QString::fromLocal8Bit(stdOut);
        const QStringList lines = text.split('\n', Qt::SkipEmptyParts);
        for (const QString &line : lines)
            appendLog(line.trimmed());
    }

    if (!stdErr.isEmpty()) {
        const QString text = QString::fromLocal8Bit(stdErr);
        const QStringList lines = text.split('\n', Qt::SkipEmptyParts);
        for (const QString &line : lines)
            appendLog(QString("[stderr] %1").arg(line.trimmed()));
    }
}

// Saca la autocomprobacion del log y la pone donde se ve.
//
// El motor se comprueba a si mismo desde v0.3c y lo dice... en el log, entre docenas de
// lineas. Ese es EXACTAMENTE el hilo comun de todo lo que salio mal en el rescate real: la
// informacion estaba delante y nadie la miraba. Un clip se recupero al 6 % y el numero paso
// desapercibido; otro salio gris y hubo que abrirlo en VLC para enterarse.
//
// Si no aparece ninguna comprobacion, se DICE. Callar seria peor: la frase la imprime
// profile.cpp, y si algun dia cambia, esto dejaria de encontrarla y nadie se enteraria.
void MainWindow::showCheckSummary()
{
    const Mode mode = currentMode();
    // El censo y el plan no reparan nada, asi que ahi no hay nada que comprobar y anunciar
    // su ausencia solo seria ruido.
    if (mode == ModeScan || mode == ModePlan) return;

    const QVector<CheckReport> reports = parseCheckReports(ui->txtLog->toPlainText());
    if (reports.isEmpty()) {
        if (mode == ModeRepair || mode == ModeCarve || mode == ModeRefAuto || mode == ModeCheck)
            appendLog("AVISO: el motor no informó de ninguna comprobación. "
                      "No se puede decir si el resultado está bien.");
        return;
    }

    int malos = 0;
    appendLog("---");
    appendLog(reports.size() == 1 ? "COMPROBACIÓN DEL RESULTADO:"
                                  : QString("COMPROBACIÓN DE %1 SALIDAS:").arg(reports.size()));
    for (const CheckReport &r : reports) {
        QString linea;
        if (r.frames >= 0) {
            linea += QString("%1 fotogramas").arg(r.frames);
            // En carving NO hay denominador a proposito: el fichero roto es un trozo de una
            // imagen y su tamano no dice nada de ese clip. No hay que inventarselo.
            if (r.expected >= 0) linea += QString(" de ~%1 que había").arg(r.expected);
        }
        if (r.decoded >= 0) {
            if (!linea.isEmpty()) linea += "; ";
            linea += QString("decodificados %1%2, errores %3")
                         .arg(r.decoded).arg(r.decoded_capped ? "+" : "").arg(r.errors);
        }
        switch (r.level()) {
        case CheckReport::Good: linea = "  OK    " + linea; break;
        case CheckReport::Warn: linea = "  OJO   " + linea; malos++; break;
        case CheckReport::Bad:  linea = "  MAL   " + linea; malos++; break;
        }
        appendLog(linea);
        if (!r.warning.isEmpty()) appendLog("        " + r.warning);
        for (const QString &h : r.hints) appendLog("        " + h);
    }

    if (malos == 0) {
        ui->labelStatus->setText(reports.size() == 1 ? "Completado y comprobado"
                                                     : "Completado — las salidas se comprobaron bien");
    } else {
        ui->labelStatus->setText(QString("Completado, pero %1 salida(s) con avisos").arg(malos));
    }
}

void MainWindow::handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    if (exitStatus != QProcess::NormalExit || exitCode != 0)
        appendLog(QString("Terminó con código %1.").arg(exitCode));

    // Quedan familias por barrer en el censo: seguir. Que una no encuentre nada es
    // normal — la imagen solo puede ser de una de ellas.
    if (!pendingRuns_.isEmpty()) {
        appendLog("---");
        startNextRun();
        return;
    }

    ui->progressRepair->setRange(0, 100);

    if (exitStatus == QProcess::NormalExit && exitCode == 0) {
        ui->labelStatus->setText("Completado");
        appendLog("Proceso finalizado correctamente.");
    } else {
        ui->labelStatus->setText("Finalizó con errores");
    }
    showCheckSummary();
    loadResults();
    setRunningState(false);
}

void MainWindow::clearTimelines()
{
    QLayoutItem *item = nullptr;
    while ((item = ui->layoutTimelines->takeAt(0)) != nullptr) {
        delete item->widget();
        delete item;
    }
}

namespace {

// EL DETALLE CLIP A CLIP DEL CENSO, EN HTML.
//
// Se construye desde CensusRow y no desde el JSON crudo, que es lo que hacia antes
// addClipmapSummary(). Tres razones concretas, no de estilo:
//   - los numeros llegan por el lector con rango comprobado (jint64,
//     gui/CensusModel.cpp:86-91), no por un cast pelado de double a int;
//   - el 'block_list' ya viene recortado del texto antes de parsear (stripBlockLists,
//     gui/CensusModel.cpp:115-128), que es de lo que va la mitad del fichero de censo;
//   - la frase de estado sale de CensusRow::status() (gui/CensusModel.cpp:346), o sea que
//     es LA MISMA que la del resumen. Si el detalle dijera una cosa y el resumen otra, el
//     usuario tendria dos verdades y ninguna en la que fiarse.
//
// Todo lo que viene del censo pasa por toHtmlEscaped(): son cadenas escritas por el motor
// que van a un QLabel de texto rico, y un '<' suelto en una nota se comia el resto de la
// linea sin decir nada.
QString censusDetailHtml(const Census &c)
{
    QString html = QString("<b>Censo %1:</b> %2 grabación(es) encontrada(s)<br/>")
                       .arg(c.familyName().toHtmlEscaped())
                       .arg(c.rows.size());
    for (const CensusRow &r : c.rows) {
        html += QString("&nbsp;&nbsp;• clip %1").arg(r.index);
        if (!r.timecode.isEmpty())
            html += ": tc " + r.timecode.toHtmlEscaped();

        QStringList datos;
        // Un 0 aqui no es "cero segundos", es "el censo no lo dice": rowFromSony solo
        // rellena 'seconds' cuando el valor existe y es > 0. Callarlo es lo honesto;
        // escribir "~0 s" seria afirmar que el clip dura un instante.
        //
        // Y se imprime SIN pasar por qint64(): la version anterior hacia
        // qint64(o.value("duration_sec_approx").toDouble()), y un 1e300 (que es JSON
        // perfectamente valido) convertido asi es comportamiento indefinido. Formateado
        // con 'f' no hay cast y sale el numero que el censo escribio, sea el que sea.
        if (r.seconds > 0)
            datos << QString("~%1 s").arg(r.seconds, 0, 'f', 0);
        // 'blocks' guarda bloques rtmd en Sony y paquetes de 188 B en TS; en MP4 no se
        // rellena y se queda en 0, por eso el guardia. Va en 64 bits porque una imagen
        // grande pasa de INT_MAX (ver la nota del campo en gui/CensusModel.h).
        if (r.blocks > 0)
            datos << QString("%1 %2").arg(r.blocks)
                         .arg(c.family == CensusFamily::MpegTs ? QStringLiteral("paquetes")
                                                               : QStringLiteral("bloques"));
        if (!datos.isEmpty())
            html += " (" + datos.join(", ") + ")";

        const QString estado = r.status();
        if (r.continuation_of >= 0)
            html += QString(" — <i>continuación del clip %1</i>").arg(r.continuation_of);
        // status() ya dice "continuacion del clip N" cuando no hay nada mas grave que
        // contar, y repetirlo sobraria. Se compara la frase ENTERA y no por prefijo a
        // proposito: si algun dia CensusModel cambia ese texto, lo peor que pasa es que el
        // dato salga dos veces, nunca que se pierda porque una comparacion floja lo dio
        // por dicho.
        if (estado != QStringLiteral("continuacion del clip ") + QString::number(r.continuation_of))
            html += " — " + estado.toHtmlEscaped();
        html += "<br/>";
    }
    return html;
}

// El panel del detalle. Recibe el layout en vez de vivir dentro de MainWindow porque
// MainWindow.h no se podia tocar en esta tanda; asi lo comparten loadResults() y
// addClipmapSummary() sin copiar las cinco lineas del widget en dos sitios.
void addCensusPanel(QWidget *parent, QLayout *layout, const Census &c)
{
    auto *label = new QLabel(parent);
    label->setTextFormat(Qt::RichText);
    label->setText(censusDetailHtml(c));
    label->setWordWrap(true);
    layout->addWidget(label);
}

} // namespace

void MainWindow::loadResults()
{
    int loaded = 0;
    const QDateTime cutoff = processStart_.addSecs(-5);

    // LOS TRES CENSOS, POR UNA SOLA PUERTA.
    //
    // Historia, para que no se repita: al principio esto solo pintaba el mapa de Sony y
    // los censos TS y MP4 se despachaban con una linea de log ("Censo mp4map: 8
    // grabacion(es)"), asi que quien escaneaba una imagen con material mixto veia el
    // detalle de una familia y un numero de las otras dos (auditoria 08-08, DEUDA 2). Se
    // arreglo a medias: TS y MP4 pasaron por CensusModel y Sony se quedo donde estaba.
    //
    // Hasta aqui esto se leia por DOS caminos distintos: el .clipmap.json de Sony lo
    // parseaba a mano addClipmapSummary() con QJsonDocument::fromJson(f.readAll()), y los
    // otros dos pasaban por CensusModel. El camino de Sony pagaba cuatro precios, y los
    // cuatro estan medidos o citados:
    //
    //  1. Cargaba el 'block_list' entero. En testbed/carving/flashE.img.clipmap.json son
    //     272.253 de sus 275.761 bytes (el 98,7 %) repartidos en 3040 entradas de 13
    //     clips, que se construyen como objetos en memoria para tirarlos acto seguido.
    //     CensusModel las recorta del texto ANTES de parsear justo para eso
    //     (stripBlockLists, gui/CensusModel.cpp:115-128).
    //  2. Sacaba los numeros con un cast pelado: int(o.value("blocks").toDouble()). Fuera
    //     de rango eso es comportamiento indefinido, y no falla: saca un numero cualquiera
    //     con pinta de valido. Es contra lo que avisa jint64 (gui/CensusModel.cpp:86-91).
    //  3. Metia tc y notas del censo tal cual en un QLabel de texto rico, sin escapar.
    //  4. Y el peor: si el .clipmap.json no abria o no parseaba, la funcion hacia
    //     'return false' y NADIE se enteraba: ni una linea de log, porque el llamante solo
    //     miraba el bool para contar. El silencio se lee como "no habia censo" cuando lo
    //     que hay es un censo roto que toca rehacer. Trampa 93 con otra ropa.
    //
    // readAllCensuses() ya busca los tres sidecars al lado de la imagen y ya quita el
    // sufijo si lo que llega es el .json en vez de la imagen (gui/CensusModel.cpp:509-518,
    // dentro de la propia readAllCensuses): no hay que repetir nada de eso aqui.
    if (currentMode() != ModeRepair) {
        const QString base = ui->editDamagedPath->text().trimmed();
        const QVector<Census> censos = readAllCensuses(base);
        for (const Census &c : censos) {
            if (!c.ok()) {
                // Se nombra la imagen y no el sidecar porque Census no guarda la ruta del
                // fichero que leyo, y los errores de parseo tampoco la traen dentro ("JSON
                // invalido (byte N)"). Se pierde precision respecto al mensaje anterior, a
                // cambio de que un censo de Sony roto deje rastro por primera vez.
                appendLog(QString("Censo %1 junto a %2: no se pudo leer%3")
                              .arg(c.family == CensusFamily::Unknown
                                       ? QStringLiteral("(familia no identificada)")
                                       : c.familyName(),
                                   QFileInfo(base).fileName(),
                                   c.error.isEmpty() ? QString() : " — " + c.error));
                continue;
            }

            // EL MISMO BLOQUE PARA LAS TRES FAMILIAS (que es lo que se arregla aqui),
            // pero diciendo solo lo que cada censo de verdad midio.
            //
            // Se cuenta por CensusRow::status() y no con los tres contadores fijos de
            // antes (sospechosos/truncados/sin indice), y la razon esta en el codigo:
            // 'suspicious' lo rellena SOLO rowFromMp4 (gui/CensusModel.cpp:322), y
            // 'truncated' y 'has_moov' igual; rowFromSony y rowFromTs no los tocan, y la
            // regla de alineacion es de MP4 por diseno (el clip 2 de image1.bin arranca en
            // 391.012.146, sin alinear, y es un clip real). Imprimir "0 sospechoso(s),
            // 0 truncado(s)" en un censo de Sony no diria "no hay": diria "nadie lo miro"
            // con cara de buena noticia. Trampa 93.
            //
            // El histograma no se dispara: sobre el censo real de 1015 clips
            // (casos/rescate-2026-08/datos.img.mp4map.json) hay CUATRO cabeceras de nota
            // distintas (999 "completo", 6 "sin moov", 5 "sin cabecera", 5 "cabecera
            // danada") mas los estados propios, o sea media docena de trozos como mucho.
            QStringList estados;
            QVector<int> cuenta;
            qint64 bytes = 0;
            int sospechosos = 0, truncados = 0, sin_indice = 0;
            for (const CensusRow &r : c.rows) {
                bytes += r.bytes;
                if (r.suspicious) sospechosos++;
                if (r.truncated) truncados++;
                if (!r.has_moov) sin_indice++;
                const QString s = r.status();
                const qsizetype at = estados.indexOf(s);
                if (at < 0) {
                    estados << s;
                    cuenta << 1;
                } else {
                    cuenta[at]++;
                }
            }
            appendLog(QString("Censo %1: %2 grabación(es), %3 GB")
                          .arg(c.familyName()).arg(c.rows.size())
                          .arg(bytes / (1024.0 * 1024 * 1024), 0, 'f', 1));
            QStringList trozos;
            for (qsizetype i = 0; i < estados.size(); i++)
                trozos << QString("%1 %2").arg(cuenta.at(i)).arg(estados.at(i));
            if (!trozos.isEmpty())
                appendLog("    " + trozos.join(" · "));
            // 'truncated' y 'has_moov' los escribe unicamente el censo MP4. Van aparte del
            // histograma por dos motivos distintos: status() no menciona 'has_moov' jamas,
            // y da UN solo veredicto por gravedad, asi que una fila sospechosa Y cortada
            // sale contada como sospechosa y su corte no se veria en ningun sitio.
            //
            // Y solo para esa familia: en Sony y TS los dos campos se quedan en false por
            // no existir, asi que un "0 cortado(s)" ahi no significaria "no hay ninguno"
            // sino "nadie lo miro". En MP4 el cero SI esta medido, y por eso se imprime.
            if (c.family == CensusFamily::Mp4 && (truncados > 0 || sin_indice > 0))
                appendLog(QString("    %1 cortado(s) · %2 sin índice (sin 'moov')")
                              .arg(truncados).arg(sin_indice));
            if (sospechosos > 0)
                appendLog("    los sospechosos son candidatos a NO ser ficheros: "
                          "un 'mdat' que aparece por azar dentro de otro vídeo");

            // El detalle clip a clip sigue siendo cosa de Sony, igual que hasta hoy.
            // Extenderlo a las otras dos no es gratis ni es decision de esta tanda: el
            // censo MP4 del caso real trae 1015 filas, y eso es un QLabel de mil lineas.
            if (c.family == CensusFamily::Sony)
                addCensusPanel(ui->scrollTimelinesContents, ui->layoutTimelines, c);
            loaded++;
        }
    }

    // informes de reparación: en la carpeta de salida y junto al archivo de entrada
    QStringList dirs;
    dirs << ui->editOutputPath->text().trimmed();
    dirs << QFileInfo(ui->editDamagedPath->text().trimmed()).absolutePath();
    QStringList seen;
    for (const QString &d : dirs) {
        if (d.isEmpty() || seen.contains(d))
            continue;
        seen << d;
        const QFileInfoList reports = QDir(d).entryInfoList({"*.report.json"}, QDir::Files, QDir::Name);
        for (const QFileInfo &fi : reports) {
            if (fi.lastModified() < cutoff)
                continue;
            if (addTimelineFromReport(fi.absoluteFilePath()))
                loaded++;
        }
    }

    if (loaded == 0)
        appendLog("No se encontraron informes nuevos para el mapa del daño.");
    else
        appendLog(QString("Mapa del daño: %1 elemento(s) cargado(s).").arg(loaded));
}

bool MainWindow::addTimelineFromReport(const QString &jsonPath)
{
    QFile f(jsonPath);
    if (!f.open(QIODevice::ReadOnly))
        return false;

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return false;

    QString title = QFileInfo(jsonPath).fileName();
    title.remove(".report.json");

    const QJsonObject obj = doc.object();
    const QJsonObject video = obj.value("video").toObject();
    if (video.value("frames_real").toDouble() <= 0 && video.value("frames_frozen").toDouble() <= 0
        && obj.value("samples_out").toDouble() <= 0) {
        ui->labelStatus->setText("Completado — SIN datos recuperables");
        appendLog(QString("ATENCIÓN: %1 no contiene ningún dato de video recuperable.").arg(title));
    }

    // El informe del camino generico (tolerancia, v0.2) tiene otros campos que el del
    // camino Sony: se resumen al log, que es donde el usuario mira el resultado.
    if (obj.contains("samples_in")) {
        QStringList bits;
        const int in = (int)obj.value("samples_in").toDouble();
        const int outn = (int)obj.value("samples_out").toDouble();
        const int dropped = (int)obj.value("samples_dropped").toDouble();
        bits << QString("%1 muestras, %2 conservadas").arg(in).arg(outn);
        if (dropped > 0)
            bits << QString("%1 descartadas por daño").arg(dropped);
        const double holes_s = obj.value("hole_seconds_estimated").toDouble();
        if (holes_s > 0)
            bits << QString("%1 s de hueco ilegible restaurados en la línea de tiempo")
                    .arg(holes_s, 0, 'f', 2);
        const int gops = (int)obj.value("decoder_gops_checked").toDouble();
        if (gops > 0)
            bits << QString("decodificador: %1 GOPs validados, %2 rechazados")
                    .arg(gops).arg((int)obj.value("decoder_gops_rejected").toDouble());
        appendLog(QString("Tolerancia — %1: %2.").arg(title, bits.join("; ")));
    }

    auto *timeline = new TimelineWidget(ui->scrollTimelinesContents);
    timeline->setReport(obj, title);
    ui->layoutTimelines->addWidget(timeline);
    return true;
}

// AVISO, y va escrito porque callarlo seria la trampa 97 (funcion escrita, probada y
// apagada): HOY NO LA LLAMA NADIE. loadResults() lee los tres censos de una vez con
// readAllCensuses(), que devuelve Census y no rutas, y esta funcion recibe una ruta.
//
// Sigue definida por dos razones. MainWindow.h:97 la declara y esta tanda solo podia tocar
// MainWindow.cpp: borrar el cuerpo dejaria la cabecera prometiendo algo que no existe, y un
// error de enlace para quien la llamara. Y lo que si se le quito es el parseo a mano (los
// cuatro defectos que estan documentados arriba, en loadResults()): ahora pasa por
// CensusModel igual que el camino vivo, asi que si alguien la llama no arrastra ninguno.
// Cuando se limpie la cabecera, van las dos juntas.
bool MainWindow::addClipmapSummary(const QString &jsonPath)
{
    const Census c = readCensus(jsonPath);
    if (!c.ok())
        return false;
    addCensusPanel(ui->scrollTimelinesContents, ui->layoutTimelines, c);
    return true;
}

void MainWindow::copyCommand()
{
    QApplication::clipboard()->setText(buildCommandPreview());
    appendLog("Comando copiado al portapapeles.");
}

void MainWindow::openOutputFolder()
{
    const QString outputDir = ui->editOutputPath->text().trimmed();
    if (!outputDir.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(outputDir));
}

// --- la pantalla de entrada (paso 1 de §9 de DISENO-APARIENCIA.md) ----------------------
//
// SE AÑADE DELANTE, NO SE REESCRIBE NADA. La pantalla densa de siempre —1.538 lineas de
// logica ya probada, con su banco de 726 filas comprobando el contrato con el motor— entra
// tal cual como segunda pagina de un QStackedWidget. Reescribirla para llegar al diseño
// nuevo habria significado tirar lo que funciona; asi el paso 1 es codigo nuevo y aislado,
// y el paso 2 es literalmente lo que ya habia.
void MainWindow::montaEntrada() {
    entrada_ = new PantallaEntrada(this);
    pilas_ = new QStackedWidget(this);

    // El orden importa: 0 es la entrada, 1 es la consola. 'setCentralWidget' se lleva el
    // widget que ui->setupUi() habia puesto, asi que hay que sacarlo antes de reparentarlo
    // o Qt lo destruye con el central viejo.
    QWidget *consola = takeCentralWidget();
    pilas_->addWidget(entrada_);

    // LA SALIDA DE VUELTA, que faltaba. 'vuelveAEntrada()' estaba escrita y NO SE LLAMABA
    // desde ningun sitio: una funcion muerta que se suponia que era la unica forma de
    // regresar. Se entraba a la consola y ya no se salia — Juan lo dijo con estas palabras:
    // "no hay forma obvia de acceder al modo facil desde el modo avanzado".
    //
    // Una puerta de ida sin puerta de vuelta no es un flujo, es una trampa. Y esto no lo
    // caza ningun banco de los que hay: todos comprueban que las cosas PASAN, y aqui el
    // fallo es que algo no pasa nunca.
    if (consola) {
        QWidget *envuelta = new QWidget(this);
        QVBoxLayout *ve = new QVBoxLayout(envuelta);
        ve->setContentsMargins(0, 0, 0, 0);
        ve->setSpacing(0);

        QWidget *barra = new QWidget(envuelta);
        barra->setAutoFillBackground(true);
        QPalette pb = barra->palette();
        pb.setColor(QPalette::Window, tokensActuales().panel);
        barra->setPalette(pb);
        QHBoxLayout *hb = new QHBoxLayout(barra);
        hb->setContentsMargins(12, 7, 12, 7);

        // TIENE QUE PARECER UN CONTROL, no una etiqueta apagada.
        //
        // La primera version era un QPushButton PLANO, en color 'tenue' y sin borde. El banco
        // decia que existia y que estaba visible, y era cierto — pero Juan repitio la misma
        // queja despues de arreglarlo, y al retratar la consola se vio por que: contraste 115
        // en la piel oscura y 137 en la clara, cuando el texto normal de esta ventana ronda
        // 230. La MITAD. Y en una pantalla donde todo lo demas son cajas con borde y botones
        // con relieve, un texto gris plano en una esquina no se lee como algo pulsable.
        //
        // Es la trampa 119 por tercera vez y con la misma leccion: 'isVisible()' NO es 'se
        // ve'. Ahora lleva el color del texto principal y un marco, como cualquier otro boton.
        const PielTokens tk = tokensActuales();
        // EL NOMBRE TIENE QUE SER SIMETRICO CON LA IDA.
        //
        // Se salia por "Modo avanzado" y se volvia por "Volver al inicio": dos nombres para
        // la misma puerta. Juan lo dijo con el boton DELANTE y bien visible —"no veo el boton
        // para salir al modo facil"— porque estaba buscando la palabra que le habian dado al
        // entrar, y esa palabra no estaba en ningun sitio.
        //
        // Un control se encuentra por su NOMBRE antes que por su sitio o su contraste. Si la
        // ida se llama X, la vuelta se llama X.
        QPushButton *atras = new QPushButton(tr("←  Modo fácil"), barra);
        atras->setObjectName("botonModoFacil");
        atras->setCursor(Qt::PointingHandCursor);
        atras->setMinimumHeight(30);
        atras->setStyleSheet(QString("QPushButton { border: 1px solid %1; background: %2; "
                                     "padding: 5px 14px; font-size: 13px; color: %3; }"
                                     "QPushButton:hover { border-color: %3; }")
                                 .arg(tk.tenue.name(), tk.papel.name(), tk.ink.name()));
        connect(atras, &QPushButton::clicked, this, &MainWindow::vuelveAEntrada);
        hb->addWidget(atras);
        hb->addStretch(1);

        ve->addWidget(barra);
        ve->addWidget(consola, 1);
        pilas_->addWidget(envuelta);
    }
    setCentralWidget(pilas_);

    connect(entrada_, &PantallaEntrada::puertaElegida, this, &MainWindow::eligePuerta);
    connect(entrada_, &PantallaEntrada::modoAvanzado, this, [this]() {
        // Sin elegir puerta: quien pulsa esto ya sabe lo que quiere y no necesita que le
        // preguntemos por donde entra.
        pilas_->setCurrentIndex(1);
    });

    entrada_->ponEstado(tr("Listo"), true);
    entrada_->ponUltimoTrabajo(QSettings().value("ultimoTrabajo").toString());
}

void MainWindow::eligePuerta(PantallaEntrada::Puerta cual, int modo) {
    // EL MODO LO TRAE LA PANTALLA, y se pone ANTES de pedir el fichero.
    //
    // Antes no lo traia: la puerta solo decia QUE se pedia y el modo lo elegia siempre la
    // deteccion automatica, asi que desde la pantalla de entrada solo se podia REPARAR.
    // Los otros diez modos existian y no habia forma de llegar a ellos sin saltar al modo
    // avanzado y buscarlos en el desplegable.
    //
    // Y va antes del dialogo a proposito: 'modeChanged()' reordena la pantalla densa segun
    // el modo, y hacerlo despues de meter la ruta deja los controles de un modo con los
    // ficheros de otro durante un instante — visible al volver del dialogo.
    if (modo >= 0 && modo < ui->comboMode->count())
        ui->comboMode->setCurrentIndex(modo);

    switch (cual) {
        case PantallaEntrada::Puerta::Video:
            pilas_->setCurrentIndex(1);
            browseDamaged();
            break;
        case PantallaEntrada::Puerta::Carpeta: {
            const QString d = QFileDialog::getExistingDirectory(
                this, tr("La carpeta con los vídeos a reparar"));
            if (d.isEmpty()) return;   // cancelar NO deja al usuario en otra pantalla
            pilas_->setCurrentIndex(1);
            ui->editDamagedPath->setText(d);
            break;
        }
        case PantallaEntrada::Puerta::Imagen: {
            const QString f = QFileDialog::getOpenFileName(
                this, tr("La imagen del disco"), QString(),
                tr("Imágenes de disco (*.img *.dd *.raw *.bin);;Todos (*)"));
            if (f.isEmpty()) return;
            pilas_->setCurrentIndex(1);
            ui->editDamagedPath->setText(f);
            break;
        }
    }
}

void MainWindow::vuelveAEntrada() {
    pilas_->setCurrentIndex(0);
}
