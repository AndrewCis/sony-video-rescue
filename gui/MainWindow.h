#pragma once

#include <QDateTime>
#include <QMainWindow>

class QAction;
class QStackedWidget;
#include <QProcess>

#include "CheckReport.h"
#include "PantallaEntrada.h"
#include "Piel.h"

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    // OJO AL ORDEN: los indices 0..3 NO se pueden mover. Son los que ya existian, y el
    // banco de pruebas sin pantalla (gui/tests/preview_dump.cpp) compara el comando que
    // genera cada combinacion contra una foto tomada ANTES de tocar nada. Los modos nuevos
    // se anaden al final a proposito: asi cualquier cambio en 0..3 salta en la comparacion
    // en vez de colarse.
    enum Mode {
        ModeRepair = 0,   // reparar un archivo dañado (el motor se elige solo)
        ModeScan = 1,     // censo de una imagen/disco crudo (las tres familias)
        ModeCarve = 2,    // reconstruir todos los clips de la imagen
        ModeProfile = 3,  // -profile-save: crear un perfil de camara reutilizable
        // --- v0.4: la cosecha de v0.3b/v0.3c y v0.4, que hasta ahora solo existia en la
        //     linea de comandos. Para quien no fuera Juan, la herramienta seguia en v0.1.
        ModeExtract = 4,  // -extract: censo -> biblioteca con nombres reales
        ModeVerify = 5,   // -verify: ¿salio todo? por TAMANO, no por presencia
        ModeRefAuto = 6,  // -repair-auto: elegir la referencia sola entre una carpeta
        ModePlan = 7,     // -recovery-plan: que releer de un disco moribundo, y en que orden
        ModeCheck = 8,    // -check / -check-full: ¿este clip esta bien?
        ModeAvcRebuild = 9, // -avc-rebuild: reconstruir un H.264 leyendo su indice del propio
                           // fichero. Va al final por lo mismo que los demas: mover un
                           // indice romperia la comparacion del banco sin pantalla.
        ModeFsNames = 10   // -fs-names: recuperar los nombres y las fechas ORIGINALES de
                           // las entradas de directorio que siguen en el disco. No estan
                           // dentro del video: sin esto, un clip carveado solo puede
                           // llamarse por lo que diga su 'moov' mas el indice del censo.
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
    // v0.5, paso 1 de DISENO-APARIENCIA.md: cambiar de piel en caliente.
    void cambiaPiel(Piel p);
public:
    // Para el banco: cambiar de piel por el mismo camino que el menu, que es el unico donde
    // aparece el fallo de los colores fijados en el constructor.
    void cambiaPielPublica(Piel p) { cambiaPiel(p); }
private slots:
    // Abre la ventana del mapa del medio sobre la imagen que haya en el campo de arriba.
    void abreMapaDelMedio();

private:
    void setupUiState();
    // El menu de Apariencia. Va en una barra de MENU a proposito: es la unica forma de
    // anadir un control sin tocar el diseno de la ventana, que es la regla que se sigue
    // aqui desde v0.4 porque quien programa esto no puede VERLA.
    void montaMenuApariencia();
    // La pantalla de entrada (paso 1). Se añade DELANTE de la consola de siempre, que pasa
    // a ser la segunda pagina del QStackedWidget sin tocar una linea de su logica.
    void montaEntrada();
    void eligePuerta(PantallaEntrada::Puerta cual, int modo);
    void vuelveAEntrada();
    // Reconstruye la pantalla de entrada al cambiar de piel: sus colores se fijan en el
    // constructor y un repintado no los toca.
    void rehazEntrada();
    void appendLog(const QString &line);
    QString buildCommandPreview() const;
    QString buildProgram() const;
    QStringList buildArguments() const;
    // Las llamadas del modo Escanear (una por familia con 'Automático'). La vista previa y
    // la ejecucion salen de aqui, de un solo sitio: cuando eran dos caminos distintos,
    // discrepaban y la interfaz mentia.
    QList<QStringList> buildScanRuns() const;
    void setRunningState(bool running);
    Mode currentMode() const;

    void clearTimelines();
    // Saca la autocomprobacion del log y la pone donde se ve (v0.4).
    void showCheckSummary();
    void loadResults();
    bool addTimelineFromReport(const QString &jsonPath);
    bool addClipmapSummary(const QString &jsonPath);

    Engine currentEngine() const;      // lo elegido en el combo
    Engine effectiveEngine() const;    // ya resuelto: 'Auto' -> lo detectado
    RefSource currentRefSource() const;

private:
    Ui::MainWindow *ui;
    // Las tres opciones del menu de Apariencia, para poder marcar la activa.
    PantallaEntrada *entrada_ = nullptr;
    QStackedWidget *pilas_ = nullptr;

    QAction *accionSistema_ = nullptr;
    QAction *accionClaro_ = nullptr;
    QAction *accionOscuro_ = nullptr;
    // La ventana del medio es UNA sola: abrirla dos veces la trae al frente en vez de
    // apilar copias que se pisan y confunden sobre cual mira que imagen.
    class VentanaMedio *ventanaMedio_ = nullptr;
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
