#pragma once

#include <functional>

#include "render/RenderSettings.h"

#include <QMainWindow>
#include <QTimer>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QActionGroup;
class QDoubleSpinBox;
class QListWidget;
class VtkViewerWidget;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);

    // Loads an STL/OBJ file directly (used for the command-line argument).
    bool loadFile(const QString& fileName);

    // Command-line helpers: turn render mode on/off, set "key=value,key=value"
    // technique options, and save the current view as PNG.
    void setRenderMode(bool on);
    void setCameraAngles(double azimuthDeg, double elevationDeg, double zoom = 1.0);
    void setRenderOptions(const QString& spec);
    bool saveImageTo(const QString& path, int scale);

private slots:
    void openStlFile();
    void openObjFile();
    void openFbxFile();

    void setSurfaceMode();
    void setSurfaceWithEdgesMode();
    void setWireframeMode();
    void resetCamera();

    void toggleBrushMode(bool checked);
    void deleteBrushSelection();
    void clearBrushSelection();
    void onBrushRadiusChanged(double value);

private:
    void createMenus();
    void createToolBar();
    void createPartsDock();
    void createRenderDock();
    void applyRenderSettings();
    void syncRenderPanel();
    void saveImageDialog();
    void loadHdrDialog();
    void startBuildUpDemo();
    void stepBuildUpDemo();
    void rebuildPartList();
    void syncPartChecks();
    void openMeshFile(const QString& filter);

private:
    VtkViewerWidget* m_viewer = nullptr;
    QAction* m_actionBrushMode = nullptr;
    QAction* m_actionDeleteSelection = nullptr;
    QAction* m_actionClearSelection = nullptr;
    QDoubleSpinBox* m_brushRadiusSpin = nullptr;
    QListWidget* m_partList = nullptr;
    QAction* m_actionColorGray = nullptr;
    QAction* m_actionColorParts = nullptr;
    QAction* m_actionColorMaterial = nullptr;

    QAction* m_actionMove = nullptr;
    QAction* m_actionRender = nullptr;

    RenderSettings m_renderSettings;
    struct TechniqueBox
    {
        QString key;
        QCheckBox* box = nullptr;
    };
    QList<TechniqueBox> m_techniqueBoxes;
    QComboBox* m_envCombo = nullptr;
    QSlider* m_exposureSlider = nullptr;
    QSlider* m_postSlider = nullptr;
    QSlider* m_contrastSlider = nullptr;
    QSlider* m_sbPowerSlider = nullptr;
    QSlider* m_lampSlider = nullptr;
    QVector<std::function<void()>> m_sliderLabels;   // refresh the value shown next to each slider
    QComboBox* m_floorCombo = nullptr;
    QSlider* m_lampHeightSlider = nullptr;
    QSlider* m_domeSlider = nullptr;
    QSlider* m_sbDistSlider = nullptr;
    QSlider* m_sbAngleSlider = nullptr;
    QSlider* m_sbHeightSlider = nullptr;
    QComboBox* m_rtFramesCombo = nullptr;
    QLabel* m_rtLabel = nullptr;
    QSlider* m_sunAzSlider = nullptr;
    QSlider* m_sunElSlider = nullptr;
    QComboBox* m_scaleCombo = nullptr;
    QPushButton* m_demoButton = nullptr;
    QLabel* m_demoLabel = nullptr;
    QTimer m_applyTimer;
    QTimer m_demoTimer;
    int m_demoStep = -1;
};
