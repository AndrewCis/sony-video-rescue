#pragma once

#include <QDateTime>
#include <QMainWindow>
#include <QProcess>

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    enum Mode {
        ModeRepair = 0,   // reparar un archivo dañado (el motor se elige solo)
        ModeScan = 1,     // censo de una imagen/disco crudo (las tres familias)
        ModeCarve = 2,    // reconstruir todos los clips de la imagen
        ModeProfile = 3   // -profile-save: crear un perfil de camara reutilizable
    };

    // Familia de formato. 'Auto' se resuelve con '-fingerprint' sobre el propio
    // fichero: el usuario no tiene por que saber si su camara graba XAVC o MPEG-TS.
    enum Engine {
        EngineAuto = 0,
        EngineSony = 1,     // -rsv-ben / -rsv-scan / -rsv-carve
        EngineTs = 2,       // -ts-repair / -ts-scan / -ts-carve
        EngineGeneric = 3   // camino clasico (+ -tolerant) / -mp4-scan / -mp4-carve
    };

    // De donde sale la referencia para reparar.
    enum RefSource {
        RefFile = 0,     // un clip sano de la misma camara
        RefLibrary = 1   // una carpeta de perfiles: -profile-repair elige y explica
    };

    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

protected:
    // Cerrar con una reparacion en marcha mataria untrunc.exe a mitad de escritura:
    // se pregunta antes (auditoria 08-08).
    void closeEvent(QCloseEvent *event) override;

private slots:
    void browseReference();
    void browseDamaged();
    void browseOutput();
    void modeChanged(int index);
    void startRepair();
    void handleProcessOutput();
    void handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void copyCommand();
    void openOutputFolder();
    void optionsChanged();
    void detectFormat();
    void handleDetectFinished(int exitCode, QProcess::ExitStatus exitStatus);

private:
    void setupUiState();
    void appendLog(const QString &line);
    QString buildCommandPreview() const;
    QString buildProgram() const;
    QStringList buildArguments() const;
    void setRunningState(bool running);
    Mode currentMode() const;

    void clearTimelines();
    void loadResults();
    bool addTimelineFromReport(const QString &jsonPath);
    bool addClipmapSummary(const QString &jsonPath);

    Engine currentEngine() const;      // lo elegido en el combo
    Engine effectiveEngine() const;    // ya resuelto: 'Auto' -> lo detectado
    RefSource currentRefSource() const;

private:
    Ui::MainWindow *ui;
    QProcess *process;
    QDateTime processStart_;

    // Deteccion de formato: se lanza en segundo plano al elegir el fichero dañado.
    QProcess *detect_;
    QString detectPath_;       // ruta PARA la que se lanzo la deteccion en curso
    QString detectedFor_;      // ruta a la que corresponde lo detectado
    Engine detectedEngine_ = EngineAuto;

    // Cola de ejecuciones encadenadas: el censo de una imagen lanza las tres familias
    // (Sony, MPEG-TS y MP4 genérico) una detrás de otra, porque el usuario no tiene por
    // qué saber de antemano qué hay dentro.
    QList<QStringList> pendingRuns_;
    void startNextRun();
};
