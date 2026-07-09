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
        ModeRepair = 0,  // -rsv-ben: reparar un archivo dañado
        ModeScan = 1,    // -rsv-scan: censo de una imagen/disco crudo
        ModeCarve = 2    // -rsv-carve: reconstruir todos los clips de la imagen
    };

    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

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

private:
    Ui::MainWindow *ui;
    QProcess *process;
    QDateTime processStart_;
};
