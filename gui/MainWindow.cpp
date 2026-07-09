#include "MainWindow.h"
#include "ui_mainwindow.h"
#include "TimelineWidget.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QFileDialog>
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
{
    ui->setupUi(this);
    setupUiState();

    connect(ui->btnBrowseReference, &QPushButton::clicked, this, &MainWindow::browseReference);
    connect(ui->btnBrowseDamaged, &QPushButton::clicked, this, &MainWindow::browseDamaged);
    connect(ui->btnBrowseOutput, &QPushButton::clicked, this, &MainWindow::browseOutput);
    connect(ui->btnStart, &QPushButton::clicked, this, &MainWindow::startRepair);
    connect(ui->btnCopyCommand, &QPushButton::clicked, this, &MainWindow::copyCommand);
    connect(ui->btnOpenOutput, &QPushButton::clicked, this, &MainWindow::openOutputFolder);
    connect(ui->comboMode, &QComboBox::currentIndexChanged, this, &MainWindow::modeChanged);
    connect(ui->editReferencePath, &QLineEdit::textChanged, this,
            [this]() { ui->txtCommandPreview->setPlainText(buildCommandPreview()); });
    connect(ui->editDamagedPath, &QLineEdit::textChanged, this,
            [this]() { ui->txtCommandPreview->setPlainText(buildCommandPreview()); });
    connect(ui->editOutputPath, &QLineEdit::textChanged, this,
            [this]() { ui->txtCommandPreview->setPlainText(buildCommandPreview()); });

    connect(process, &QProcess::readyReadStandardOutput, this, &MainWindow::handleProcessOutput);
    connect(process, &QProcess::readyReadStandardError, this, &MainWindow::handleProcessOutput);
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, &MainWindow::handleProcessFinished);

    ui->txtCommandPreview->setPlainText(buildCommandPreview());
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::setupUiState()
{
    setWindowTitle("Untrunc GUI — rescate de video Sony");
    resize(1200, 820);

    ui->comboMode->addItem("Reparar archivo dañado (RSV / MP4)");
    ui->comboMode->addItem("Escanear imagen o disco (censo, sin referencia)");
    ui->comboMode->addItem("Rescatar imagen completa (todos los clips)");

    ui->checkSonyMode->setChecked(true);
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

void MainWindow::modeChanged(int index)
{
    const Mode mode = static_cast<Mode>(index);

    const bool needsReference = (mode != ModeScan);
    ui->labelReference->setEnabled(needsReference);
    ui->editReferencePath->setEnabled(needsReference);
    ui->btnBrowseReference->setEnabled(needsReference);
    ui->checkSonyMode->setEnabled(mode == ModeRepair);

    switch (mode) {
    case ModeRepair:
        ui->labelDamaged->setText("Archivo dañado (RSV o MP4)");
        ui->btnStart->setText("Iniciar reparación");
        ui->labelActionDescription->setText(
            "Repara un archivo dañado usando un clip sano de la misma cámara como referencia. "
            "Genera el video reparado y un informe del daño.");
        break;
    case ModeScan:
        ui->labelDamaged->setText("Imagen de disco o blob crudo (.bin, .img, .dd…)");
        ui->btnStart->setText("Escanear imagen");
        ui->labelActionDescription->setText(
            "Escanea cualquier imagen cruda buscando grabaciones Sony supervivientes. "
            "No necesita referencia; produce el censo <imagen>.clipmap.json.");
        break;
    case ModeCarve:
        ui->labelDamaged->setText("Imagen de disco o blob crudo (.bin, .img, .dd…)");
        ui->btnStart->setText("Rescatar todos los clips");
        ui->labelActionDescription->setText(
            "Escanea la imagen y reconstruye cada grabación encontrada como un MP4 propio, "
            "fusionando fragmentos de la misma toma y congelando los huecos.");
        break;
    }

    ui->txtCommandPreview->setPlainText(buildCommandPreview());
}

void MainWindow::browseReference()
{
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Seleccionar archivo de referencia (clip sano de la misma cámara)",
        QString(),
        "Videos MP4 (*.mp4 *.MP4);;Todos los archivos (*.*)");

    if (!path.isEmpty())
        ui->editReferencePath->setText(path);
}

void MainWindow::browseDamaged()
{
    const QString filter = (currentMode() == ModeRepair)
        ? "Videos dañados (*.rsv *.RSV *.mp4 *.MP4);;Todos los archivos (*.*)"
        : "Imágenes de disco (*.bin *.img *.dd *.raw);;Todos los archivos (*.*)";

    const QString path = QFileDialog::getOpenFileName(
        this,
        (currentMode() == ModeRepair) ? "Seleccionar archivo dañado" : "Seleccionar imagen o blob",
        QString(),
        filter);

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
    case ModeRepair:
        if (ui->checkSonyMode->isChecked())
            args << "-rsv-ben";
        args << "-dst" << ui->editOutputPath->text();
        args << ui->editReferencePath->text();
        args << ui->editDamagedPath->text();
        break;
    case ModeScan:
        args << "-rsv-scan";
        args << ui->editDamagedPath->text();
        break;
    case ModeCarve:
        args << "-rsv-carve";
        args << "-dst" << ui->editOutputPath->text();
        args << ui->editReferencePath->text();
        args << ui->editDamagedPath->text();
        break;
    }

    return args;
}

QString MainWindow::buildCommandPreview() const
{
    QStringList parts;
    parts << "untrunc.exe";

    const QStringList args = buildArguments();
    for (const QString &arg : args) {
        if (arg.contains(' '))
            parts << QString("\"%1\"").arg(arg);
        else
            parts << arg;
    }

    return parts.join(' ');
}

void MainWindow::setRunningState(bool running)
{
    ui->btnStart->setEnabled(!running);
    ui->comboMode->setEnabled(!running);
    ui->btnBrowseReference->setEnabled(!running && currentMode() != ModeScan);
    ui->btnBrowseDamaged->setEnabled(!running);
    ui->btnBrowseOutput->setEnabled(!running);
    ui->checkSonyMode->setEnabled(!running && currentMode() == ModeRepair);
    ui->checkVerbose->setEnabled(!running);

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

    if (damaged.isEmpty()) {
        QMessageBox::warning(this, "Datos incompletos", "Debes seleccionar el archivo o imagen de entrada.");
        return;
    }
    if (mode != ModeScan && reference.isEmpty()) {
        QMessageBox::warning(this, "Datos incompletos",
                             "Este modo necesita un clip de referencia sano de la misma cámara.");
        return;
    }
    if (mode != ModeScan && outputDir.isEmpty()) {
        QMessageBox::warning(this, "Datos incompletos", "Debes seleccionar la carpeta de salida.");
        return;
    }

    const QString program = buildProgram();
    if (!QFileInfo::exists(program)) {
        QMessageBox::critical(this, "untrunc.exe no encontrado",
                              "No se encontró untrunc.exe junto a la interfaz. Colócalo en la misma carpeta que esta aplicación.");
        return;
    }

    if (mode != ModeScan)
        QDir().mkpath(outputDir);

    ui->txtLog->clear();
    clearTimelines();
    ui->txtCommandPreview->setPlainText(buildCommandPreview());
    ui->labelStatus->setText("Procesando...");
    ui->progressRepair->setRange(0, 0);
    processStart_ = QDateTime::currentDateTime();

    appendLog("Iniciando...");
    appendLog(QString("Comando: %1").arg(buildCommandPreview()));

    process->setProgram(program);
    process->setArguments(buildArguments());
    process->setWorkingDirectory(outputDir.isEmpty() ? QFileInfo(damaged).absolutePath() : outputDir);
    process->start();

    if (!process->waitForStarted(3000)) {
        QMessageBox::critical(this, "No se pudo iniciar el proceso",
                              "La interfaz no pudo lanzar untrunc.exe.");
        ui->labelStatus->setText("Error al iniciar");
        ui->progressRepair->setRange(0, 100);
        ui->progressRepair->setValue(0);
        return;
    }

    setRunningState(true);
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

void MainWindow::handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    ui->progressRepair->setRange(0, 100);

    if (exitStatus == QProcess::NormalExit && exitCode == 0) {
        ui->labelStatus->setText("Completado");
        appendLog("Proceso finalizado correctamente.");
        loadResults();
    } else {
        ui->labelStatus->setText("Finalizó con errores");
        appendLog(QString("El proceso terminó con código %1.").arg(exitCode));
    }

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

void MainWindow::loadResults()
{
    int loaded = 0;
    const QDateTime cutoff = processStart_.addSecs(-5);

    // censo de imagen (scan/carve): junto a la imagen de entrada
    const QString clipmapPath = ui->editDamagedPath->text().trimmed() + ".clipmap.json";
    if (currentMode() != ModeRepair && QFileInfo::exists(clipmapPath)) {
        if (addClipmapSummary(clipmapPath))
            loaded++;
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

    const QJsonObject video = doc.object().value("video").toObject();
    if (video.value("frames_real").toDouble() <= 0 && video.value("frames_frozen").toDouble() <= 0) {
        ui->labelStatus->setText("Completado — SIN datos recuperables");
        appendLog(QString("ATENCIÓN: %1 no contiene ningún dato de video recuperable.").arg(title));
    }

    auto *timeline = new TimelineWidget(ui->scrollTimelinesContents);
    timeline->setReport(doc.object(), title);
    ui->layoutTimelines->addWidget(timeline);
    return true;
}

bool MainWindow::addClipmapSummary(const QString &jsonPath)
{
    QFile f(jsonPath);
    if (!f.open(QIODevice::ReadOnly))
        return false;

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return false;

    const QJsonArray clips = doc.object().value("clips").toArray();
    QString html = QString("<b>Censo de la imagen:</b> %1 grabación(es) encontrada(s)<br/>").arg(clips.size());
    for (const auto &c : clips) {
        const QJsonObject o = c.toObject();
        html += QString("&nbsp;&nbsp;• clip %1: tc %2 → %3 (~%4 s, %5 bloques)")
                    .arg(int(o.value("idx").toDouble()))
                    .arg(o.value("tc_start").toString())
                    .arg(o.value("tc_end").toString())
                    .arg(qint64(o.value("duration_sec_approx").toDouble()))
                    .arg(int(o.value("blocks").toDouble()));
        const int cont = int(o.value("continuation_of").toDouble());
        if (cont >= 0)
            html += QString(" — <i>continuación del clip %1</i>").arg(cont);
        html += "<br/>";
    }

    auto *label = new QLabel(ui->scrollTimelinesContents);
    label->setTextFormat(Qt::RichText);
    label->setText(html);
    label->setWordWrap(true);
    ui->layoutTimelines->addWidget(label);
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
