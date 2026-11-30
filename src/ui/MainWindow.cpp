#include "ui/MainWindow.h"

#include "io/FbxLoader.h"
#include "io/MeshLoader.h"
#include "render/RenderEffects.h"
#include "viewer/VtkViewerWidget.h"

#include <QAction>
#include <QActionGroup>
#include <QFileInfo>
#include <QTimer>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QFormLayout>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QToolBar>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    m_viewer = new VtkViewerWidget(this);
    setCentralWidget(m_viewer);

    createMenus();
    createToolBar();
    createPartsDock();
    createRenderDock();

    // Esc: deselect the selected part (list + highlight in the view) and any brush selection.
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escape, &QShortcut::activated, this, [this]()
    {
        m_partList->setCurrentRow(-1);
        m_partList->clearSelection();
        m_viewer->highlightPart(-1);
        m_viewer->clearBrushSelection();
        statusBar()->showMessage(tr("선택 해제"), 2000);
    });

    statusBar()->showMessage(tr("Ready"));
    resize(1200, 800);
    setWindowTitle(tr("Qt VTK Brush Viewer"));
}

void MainWindow::createMenus()
{
    auto* fileMenu = menuBar()->addMenu(tr("&File"));
    fileMenu->addAction(tr("Open &STL..."), this, &MainWindow::openStlFile);
    fileMenu->addAction(tr("Open &OBJ..."), this, &MainWindow::openObjFile);
    fileMenu->addAction(tr("Open &FBX..."), this, &MainWindow::openFbxFile);
    fileMenu->addSeparator();
    fileMenu->addAction(tr("E&xit"), this, &QWidget::close);

    auto* viewMenu = menuBar()->addMenu(tr("&View"));
    viewMenu->addAction(tr("&Surface"), this, &MainWindow::setSurfaceMode);
    viewMenu->addAction(tr("Surface with &Mesh"), this, &MainWindow::setSurfaceWithEdgesMode);
    viewMenu->addAction(tr("&Wireframe"), this, &MainWindow::setWireframeMode);
    viewMenu->addSeparator();

    auto* floorAction = viewMenu->addAction(tr("Show &Floor"));
    floorAction->setCheckable(true);
    floorAction->setChecked(m_viewer->floorVisible());
    connect(floorAction, &QAction::toggled, m_viewer, &VtkViewerWidget::setFloorVisible);

    auto* colorGroup = new QActionGroup(this);
    m_actionColorGray = viewMenu->addAction(tr("Color: &Gray"));
    m_actionColorParts = viewMenu->addAction(tr("Color: by &Part"));
    m_actionColorMaterial = viewMenu->addAction(tr("&Lit: 재질 + 후처리 (기본)"));
    for (QAction* a : {m_actionColorGray, m_actionColorParts, m_actionColorMaterial})
    {
        a->setCheckable(true);
        colorGroup->addAction(a);
    }
    m_actionColorMaterial->setChecked(true);
    connect(m_actionColorGray, &QAction::triggered, this,
            [this]() { m_viewer->setColorMode(VtkViewerWidget::ColorMode::Gray); });
    connect(m_actionColorParts, &QAction::triggered, this,
            [this]() { m_viewer->setColorMode(VtkViewerWidget::ColorMode::ByPart); });
    connect(m_actionColorMaterial, &QAction::triggered, this,
            [this]() { m_viewer->setColorMode(VtkViewerWidget::ColorMode::Material); });

    viewMenu->addSeparator();
    viewMenu->addAction(tr("&Reset Camera"), this, &MainWindow::resetCamera);

    auto* editMenu = menuBar()->addMenu(tr("&Edit"));
    auto* brushAction = editMenu->addAction(tr("Brush Select"));
    brushAction->setCheckable(true);
    connect(brushAction, &QAction::toggled, this, &MainWindow::toggleBrushMode);

    auto* deleteAction = editMenu->addAction(tr("Delete Selected"));
    connect(deleteAction, &QAction::triggered, this, &MainWindow::deleteBrushSelection);

    auto* clearAction = editMenu->addAction(tr("Clear Selection"));
    connect(clearAction, &QAction::triggered, this, &MainWindow::clearBrushSelection);
}

void MainWindow::createToolBar()
{
    auto* toolBar = addToolBar(tr("Main"));

    toolBar->addAction(tr("Open STL"), this, &MainWindow::openStlFile);
    toolBar->addAction(tr("Open OBJ"), this, &MainWindow::openObjFile);
    toolBar->addAction(tr("Open FBX"), this, &MainWindow::openFbxFile);

    toolBar->addSeparator();
    toolBar->addAction(tr("Surface"), this, &MainWindow::setSurfaceMode);
    toolBar->addAction(tr("Surface with Mesh"), this, &MainWindow::setSurfaceWithEdgesMode);
    toolBar->addAction(tr("Wireframe"), this, &MainWindow::setWireframeMode);
    toolBar->addAction(tr("Reset Camera"), this, &MainWindow::resetCamera);

    toolBar->addSeparator();

    m_actionBrushMode = toolBar->addAction(tr("Brush"));
    m_actionBrushMode->setCheckable(true);
    connect(m_actionBrushMode, &QAction::toggled, this, &MainWindow::toggleBrushMode);

    m_actionDeleteSelection = toolBar->addAction(tr("Delete"));
    connect(m_actionDeleteSelection, &QAction::triggered, this, &MainWindow::deleteBrushSelection);

    m_actionClearSelection = toolBar->addAction(tr("Clear"));
    connect(m_actionClearSelection, &QAction::triggered, this, &MainWindow::clearBrushSelection);

    m_brushRadiusSpin = new QDoubleSpinBox(this);
    m_brushRadiusSpin->setRange(2.0, 300.0);
    m_brushRadiusSpin->setSingleStep(2.0);
    m_brushRadiusSpin->setDecimals(1);
    m_brushRadiusSpin->setSuffix(tr(" px"));
    m_brushRadiusSpin->setValue(20.0);
    connect(m_brushRadiusSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, &MainWindow::onBrushRadiusChanged);

    toolBar->addWidget(m_brushRadiusSpin);

    // Camera lock and render mode are independent toggles.
    addToolBarBreak();
    auto* modeBar = addToolBar(tr("Mode"));

    m_actionMove = modeBar->addAction(tr("Move (카메라 이동)"));
    m_actionMove->setCheckable(true);
    m_actionMove->setChecked(true);
    m_actionMove->setToolTip(tr("켜면 카메라를 움직일 수 있어요 (우클릭 + WASD). 끄면 지금 뷰로 고정돼요."));
    connect(m_actionMove, &QAction::toggled, this, [this](bool on)
    {
        m_viewer->setNavigationEnabled(on);
        statusBar()->showMessage(on ? tr("카메라 이동 켜짐") : tr("뷰 고정됨"), 3000);
    });

    m_actionRender = modeBar->addAction(tr("Render (사실적 렌더링)"));
    m_actionRender->setCheckable(true);
    m_actionRender->setToolTip(tr("켜면 레이트레이싱(과 선택한 경우 피사계 심도)이 켜진 고화질 렌더링으로 바뀌어요."));
    connect(m_actionRender, &QAction::toggled, this, [this](bool on)
    {
        if (on && m_actionBrushMode->isChecked())
            m_actionBrushMode->setChecked(false);
        m_actionBrushMode->setEnabled(!on);
        m_viewer->setRenderMode(on);
        statusBar()->showMessage(on ? tr("렌더링 모드") : tr("이동(편집) 모드"), 3000);
    });

    modeBar->addAction(tr("Save Image..."), this, &MainWindow::saveImageDialog);
}

void MainWindow::createPartsDock()
{
    auto* dock = new QDockWidget(tr("Parts"), this);
    dock->setObjectName("PartsDock");

    auto* panel = new QWidget(dock);
    auto* layout = new QVBoxLayout(panel);

    auto* hint = new QLabel(
        tr("Check = visible. Select a part to highlight it (or click it in the view).\n"
           "Fly camera: hold the right mouse button, move the mouse to look, "
           "W/A/S/D to move, E/Q up/down, Shift = fast, wheel = speed."),
        panel);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    m_partList = new QListWidget(panel);
    layout->addWidget(m_partList, 1);

    auto* buttons = new QHBoxLayout();
    auto* showAll = new QPushButton(tr("Show All"), panel);
    auto* hideAll = new QPushButton(tr("Hide All"), panel);
    auto* isolate = new QPushButton(tr("Isolate"), panel);
    buttons->addWidget(showAll);
    buttons->addWidget(hideAll);
    buttons->addWidget(isolate);
    layout->addLayout(buttons);

    dock->setWidget(panel);
    addDockWidget(Qt::LeftDockWidgetArea, dock);

    connect(m_viewer, &VtkViewerWidget::partsChanged, this, &MainWindow::rebuildPartList);
    connect(m_viewer, &VtkViewerWidget::partPicked, this, [this](int part)
    {
        if (part >= 0 && part < m_partList->count())
            m_partList->setCurrentRow(part);
    });

    connect(m_partList, &QListWidget::itemChanged, this, [this](QListWidgetItem* item)
    {
        m_viewer->setPartVisible(m_partList->row(item), item->checkState() == Qt::Checked);
    });
    connect(m_partList, &QListWidget::currentRowChanged, this, [this](int row)
    {
        m_viewer->highlightPart(row);
    });

    connect(showAll, &QPushButton::clicked, this, [this]()
    {
        m_viewer->setAllPartsVisible(true);
        syncPartChecks();
    });
    connect(hideAll, &QPushButton::clicked, this, [this]()
    {
        m_viewer->setAllPartsVisible(false);
        syncPartChecks();
    });
    connect(isolate, &QPushButton::clicked, this, [this]()
    {
        const int row = m_partList->currentRow();
        if (row < 0)
            return;
        m_viewer->isolatePart(row);
        syncPartChecks();
    });
}

void MainWindow::createRenderDock()
{
    auto* dock = new QDockWidget(tr("렌더링"), this);
    dock->setObjectName("RenderDock");

    auto* panel = new QWidget(dock);
    auto* layout = new QVBoxLayout(panel);

    auto* hint = new QLabel(
        tr("체크를 껐다 켜면서 화면 변화를 비교해 보세요.\n"
           "레이트레이싱·피사계 심도는 Render 모드에서만,\n"
           "마우스를 올리면 설명이 나와요."),
        panel);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    struct Item
    {
        const char* key;
        const char* label;
        const char* tip;
    };
    static const Item items[] = {
        {"pbr", "PBR 재질", "Physically Based Rendering: 파일에서 읽은 색·금속성·거칠기로 빛을 물리 법칙에 가깝게 계산해요. 끄면 예전 방식(Phong)으로 돌아가요."},
        {"coat", "클리어코트 (차량 도장 · 광택 바닥)", "Clear coat: 도장 위에 투명 코팅층을 한 겹 더 계산해서 차 특유의 깊은 광택을 만들어요."},
        {"ibl", "환경 조명 (IBL)", "Image-Based Lighting: 하늘 이미지를 광원으로 써서 부드러운 조명과 주변 반사를 만들어요."},
        {"tex", "텍스처 맵 (FBX에 연결된 이미지)", "FBX 재질에 연결된 이미지(색·노멀·러프니스 맵)를 입혀요. FBX 옆의 텍스처 폴더에서 파일 이름으로 찾아요."},
        {"glass", "유리 (선팅 창 · 투명 램프 렌즈)", "이름이 Glass인 재질을 반투명 유리로 보여줘요. 창문은 어두운 선팅, 헤드라이트·브레이크등 렌즈는 투명하게 처리해요."},
        {"softbox", "코너 소프트박스 조명 (스튜디오)", "차의 앞뒤 좌우 네 모서리에서 차를 향해 살짝 위에서 비추는 면 발광 조명 4개예요. 밝기와 위치는 아래 '소프트박스' 조절바로 바꿔요."},
        {"lamps", "램프 발광", "헤드램프·테일램프 재질에 발광을 줘요. (레이트레이싱에서는 주변을 실제로 비춰요)"},
        {"sky", "하늘 배경 (Skybox)", "카메라를 둘러싼 하늘 이미지를 배경으로 그려요."},
        {"floor", "바닥", "광택 있는 단색 스튜디오 바닥이에요. 색은 아래 '바닥 색'에서 골라요."},
        {"reflection", "바닥 반사", "바닥 아래에 뒤집은 차를 두고 살짝 투명한 바닥 너머로 보이게 해서 반사를 흉내 내요."},
        {"shadows", "그림자 (소프트 투영 + 접지 그림자)", "차의 모든 삼각형을 태양 방향으로 바닥에 투영해 부드러운 그림자를 만들고, 바닥에 가까운 부분은 접지 그림자로 더 어둡게 눌러줘요. (VTK의 그림자 맵 패스를 시험해 봤지만 이 PBR 장면에서는 그림자가 나타나지 않아 직접 구현했어요)"},
        {"ssao", "SSAO (주변광 차폐)", "Screen Space Ambient Occlusion: 틈새와 맞닿는 곳을 화면 깊이로 어둡게 만들어 입체감을 줘요."},
        {"tone", "톤 매핑 (ACES)", "밝기 범위가 넓은 HDR 결과를 영화 같은 색감으로 화면에 맞게 압축해요."},
        {"fxaa", "FXAA 안티앨리어싱", "경계선의 계단 현상을 부드럽게 만들어요."},
        {"dof", "피사계 심도 (Render 모드 전용)", "화면 중앙에 초점을 맞추고 앞뒤를 흐리게 해요. (레이트레이싱에서는 실제 렌즈 조리개로 계산해요)"},
        {"post", "시네마틱 후처리 (블룸·비네팅·색수차·그레인)", "완성된 화면에 한 번 더 입히는 효과예요. 램프·반사 하이라이트가 번지는 블룸, 가장자리를 어둡게 하는 비네팅, 모서리의 색수차, 영화 같은 컬러 그레이딩, 필름 그레인이 들어가요."},
        {"denoise", "AI 디노이저 (OIDN)", "Intel Open Image Denoise: 패스 트레이싱 특유의 노이즈를 AI로 제거해요. 프레임 누적이 끝난 최종 이미지에 적용돼요."},
        {"rt", "레이트레이싱 (Render 모드 전용)", "빛을 광선으로 추적해서 진짜 반사·부드러운 그림자·전역조명(주변 반사광)·유리를 계산해요. 한 장면을 고정해 두면 프레임이 누적되면서 점점 깨끗해져요. (래스터 전용 기법인 SSAO/FXAA/바닥 반사 모사는 자동으로 꺼져요)"},
    };

    for (const Item& item : items)
    {
        auto* box = new QCheckBox(tr(item.label), panel);
        box->setToolTip(tr(item.tip));
        layout->addWidget(box);
        if (QString::fromLatin1(item.key) == QLatin1String("rt") && !RenderEffects::rayTracingAvailable())
        {
            box->setEnabled(false);
            box->setToolTip(tr("이 빌드에는 OSPRay(레이트레이싱)가 없어요."));
        }

        const QString key = QString::fromLatin1(item.key);
        m_techniqueBoxes.append({key, box});
        connect(box, &QCheckBox::toggled, this, [this, key](bool on)
        {
            m_renderSettings.set(key, on ? 1.0 : 0.0);
            applyRenderSettings();
        });
    }

    auto* form = new QFormLayout();
    m_envCombo = new QComboBox(panel);
    m_envCombo->addItem(tr("낮 하늘"));
    m_envCombo->addItem(tr("스튜디오 (천장 조명 + 소프트박스)"));
    form->addRow(tr("환경"), m_envCombo);
    connect(m_envCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx)
    {
        m_renderSettings.env = idx;
        applyRenderSettings();
    });

    // A slider row with its current value written next to it.
    auto addSliderRow = [this, form, panel](const QString& text, QSlider* slider, double scale, const QString& suffix)
    {
        auto* row = new QWidget(panel);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* value = new QLabel(row);
        value->setMinimumWidth(48);
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        h->addWidget(slider, 1);
        h->addWidget(value);
        form->addRow(text, row);
        auto update = [slider, value, scale, suffix]()
        {
            const double v = slider->value() * scale;
            value->setText(QString::number(v, 'f', scale < 1.0 ? 2 : 0) + suffix);
        };
        connect(slider, &QSlider::valueChanged, value, update);
        m_sliderLabels.append(update);
    };

    m_floorCombo = new QComboBox(panel);
    m_floorCombo->addItem(tr("흰색"));
    m_floorCombo->addItem(tr("검은색"));
    form->addRow(tr("바닥 색"), m_floorCombo);
    connect(m_floorCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx)
    {
        m_renderSettings.floorColor = idx;
        applyRenderSettings();
    });

    m_exposureSlider = new QSlider(Qt::Horizontal, panel);
    m_exposureSlider->setRange(20, 300);
    m_exposureSlider->setValue(100);
    addSliderRow(tr("노출"), m_exposureSlider, 0.01, QString());

    m_postSlider = new QSlider(Qt::Horizontal, panel);
    m_postSlider->setRange(0, 200);
    m_postSlider->setValue(100);
    addSliderRow(tr("후처리 세기"), m_postSlider, 1.0, QStringLiteral("%"));

    m_contrastSlider = new QSlider(Qt::Horizontal, panel);
    m_contrastSlider->setRange(0, 200);
    m_contrastSlider->setValue(50);
    m_contrastSlider->setToolTip(tr("후처리 색 보정의 대비. 낮추면 어두운 부분(그릴 등)의 디테일이 덜 뭉개져요. 0% = 대비 보정 없음, 100% = 이전 설정"));
    addSliderRow(tr("후처리 대비"), m_contrastSlider, 1.0, QStringLiteral("%"));

    m_lampSlider = new QSlider(Qt::Horizontal, panel);
    m_lampSlider->setRange(0, 400);
    m_lampSlider->setToolTip(tr("천장 라인 조명 10개의 밝기 (기본 100%, 0이면 꺼짐)"));
    addSliderRow(tr("천장 조명 세기"), m_lampSlider, 1.0, QStringLiteral("%"));

    m_lampHeightSlider = new QSlider(Qt::Horizontal, panel);
    m_lampHeightSlider->setRange(40, 200);
    m_lampHeightSlider->setToolTip(tr("바닥에서 천장 조명까지의 높이 (차 크기 기준 %, 기본 90%)"));
    addSliderRow(tr("천장 조명 높이"), m_lampHeightSlider, 1.0, QStringLiteral("%"));

    m_domeSlider = new QSlider(Qt::Horizontal, panel);
    m_domeSlider->setRange(0, 400);
    m_domeSlider->setToolTip(tr("위쪽의 은은한 밝은 돔. 화면엔 안 보이고 도장·검은 트림에 비치는 반사와 은은한 채광만 줘요 (기본 100%)"));
    addSliderRow(tr("돔 밝기"), m_domeSlider, 1.0, QStringLiteral("%"));

    m_sbPowerSlider = new QSlider(Qt::Horizontal, panel);
    m_sbPowerSlider->setRange(0, 400);
    m_sbPowerSlider->setValue(100);
    m_sbPowerSlider->setToolTip(tr("코너 소프트박스 조명의 밝기 (기본 100%)"));
    addSliderRow(tr("소프트박스 세기"), m_sbPowerSlider, 1.0, QStringLiteral("%"));

    m_sbDistSlider = new QSlider(Qt::Horizontal, panel);
    m_sbDistSlider->setRange(40, 200);
    m_sbDistSlider->setValue(85);
    m_sbDistSlider->setToolTip(tr("차 중심에서 코너 소프트박스까지의 수평 거리 (차 크기 기준 %, 기본 85%)"));
    addSliderRow(tr("소프트박스 거리"), m_sbDistSlider, 1.0, QStringLiteral("%"));

    m_sbAngleSlider = new QSlider(Qt::Horizontal, panel);
    m_sbAngleSlider->setRange(0, 90);
    m_sbAngleSlider->setValue(40);
    m_sbAngleSlider->setToolTip(tr("차 길이 방향에서 벌어진 각도. 0° = 정면/후면, 90° = 옆면 (기본 40°)"));
    addSliderRow(tr("소프트박스 각도"), m_sbAngleSlider, 1.0, QStringLiteral("°"));

    m_sbHeightSlider = new QSlider(Qt::Horizontal, panel);
    m_sbHeightSlider->setRange(10, 150);
    m_sbHeightSlider->setValue(42);
    m_sbHeightSlider->setToolTip(tr("바닥에서 소프트박스 중심까지의 높이 (차 크기 기준 %, 기본 42%)"));
    addSliderRow(tr("소프트박스 높이"), m_sbHeightSlider, 1.0, QStringLiteral("%"));

    m_sunAzSlider = new QSlider(Qt::Horizontal, panel);
    m_sunAzSlider->setRange(0, 359);
    addSliderRow(tr("태양 방향"), m_sunAzSlider, 1.0, QStringLiteral("°"));

    m_sunElSlider = new QSlider(Qt::Horizontal, panel);
    m_sunElSlider->setRange(5, 85);
    addSliderRow(tr("태양 높이"), m_sunElSlider, 1.0, QStringLiteral("°"));
    layout->addLayout(form);

    for (QSlider* s : {m_exposureSlider, m_postSlider, m_contrastSlider, m_sbPowerSlider, m_sunAzSlider, m_sunElSlider, m_lampSlider, m_lampHeightSlider, m_domeSlider,
                       m_sbDistSlider, m_sbAngleSlider, m_sbHeightSlider})
    {
        connect(s, &QSlider::valueChanged, this, [this]()
        {
            m_renderSettings.exposure = m_exposureSlider->value() / 100.0;
            m_renderSettings.postStrength = m_postSlider->value() / 100.0;
            m_renderSettings.postContrast = m_contrastSlider->value() / 100.0;
            m_renderSettings.softboxPower = m_sbPowerSlider->value() / 100.0;
            m_renderSettings.lampPower = m_lampSlider->value() / 100.0;
            m_renderSettings.lampHeight = m_lampHeightSlider->value() / 100.0;
            m_renderSettings.dome = m_domeSlider->value() / 100.0;
            m_renderSettings.softboxDistance = m_sbDistSlider->value() / 100.0;
            m_renderSettings.softboxAngle = m_sbAngleSlider->value();
            m_renderSettings.softboxHeight = m_sbHeightSlider->value() / 100.0;
            m_renderSettings.sunAzimuth = m_sunAzSlider->value();
            m_renderSettings.sunElevation = m_sunElSlider->value();
            m_applyTimer.start();   // wait until the slider stops moving
        });
    }

    m_rtFramesCombo = new QComboBox(panel);
    m_rtFramesCombo->addItem(tr("16 (빠름)"), 16);
    m_rtFramesCombo->addItem(tr("64"), 64);
    m_rtFramesCombo->addItem(tr("256"), 256);
    m_rtFramesCombo->addItem(tr("1024 (고화질)"), 1024);
    m_rtFramesCombo->setCurrentIndex(1);
    form->addRow(tr("레이트레이싱 프레임"), m_rtFramesCombo);
    connect(m_rtFramesCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx)
    {
        m_renderSettings.rtFrames = m_rtFramesCombo->itemData(idx).toInt();
        applyRenderSettings();
    });

    m_rtLabel = new QLabel(panel);
    layout->addWidget(m_rtLabel);
    connect(m_viewer, &VtkViewerWidget::rayTracingProgress, this, [this](int done, int total)
    {
        if (total <= 0)
            m_rtLabel->clear();
        else
            m_rtLabel->setText(tr("레이트레이싱: %1 / %2 프레임%3").arg(done).arg(total).arg(done >= total ? tr("  — 완료") : QString()));
    });

    auto* hdrButton = new QPushButton(tr("HDRI 파일 불러오기..."), panel);
    layout->addWidget(hdrButton);
    connect(hdrButton, &QPushButton::clicked, this, &MainWindow::loadHdrDialog);

    m_demoButton = new QPushButton(tr("기법 하나씩 켜 보기"), panel);
    layout->addWidget(m_demoButton);
    connect(m_demoButton, &QPushButton::clicked, this, &MainWindow::startBuildUpDemo);

    m_demoLabel = new QLabel(panel);
    m_demoLabel->setWordWrap(true);
    layout->addWidget(m_demoLabel);

    auto* saveRow = new QHBoxLayout();
    m_scaleCombo = new QComboBox(panel);
    m_scaleCombo->addItem(tr("1x (화면 크기)"), 1);
    m_scaleCombo->addItem(tr("2x"), 2);
    auto* saveButton = new QPushButton(tr("이미지 저장..."), panel);
    saveRow->addWidget(m_scaleCombo);
    saveRow->addWidget(saveButton);
    layout->addLayout(saveRow);
    connect(saveButton, &QPushButton::clicked, this, &MainWindow::saveImageDialog);

    layout->addStretch(1);
    auto* scroll = new QScrollArea(dock);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(panel);
    dock->setWidget(scroll);
    addDockWidget(Qt::RightDockWidgetArea, dock);

    m_applyTimer.setSingleShot(true);
    m_applyTimer.setInterval(150);
    connect(&m_applyTimer, &QTimer::timeout, this, &MainWindow::applyRenderSettings);

    m_demoTimer.setInterval(2000);
    connect(&m_demoTimer, &QTimer::timeout, this, &MainWindow::stepBuildUpDemo);

    syncRenderPanel();
}

void MainWindow::applyRenderSettings()
{
    m_viewer->setRenderSettings(m_renderSettings);
    m_renderSettings = m_viewer->renderSettings();
    syncRenderPanel();
}

void MainWindow::syncRenderPanel()
{
    for (const TechniqueBox& tb : m_techniqueBoxes)
    {
        const QSignalBlocker blocker(tb.box);
        bool value = false;
        if (tb.key == "pbr") value = m_renderSettings.pbr;
        else if (tb.key == "coat") value = m_renderSettings.coat;
        else if (tb.key == "ibl") value = m_renderSettings.ibl;
        else if (tb.key == "sky") value = m_renderSettings.sky;
        else if (tb.key == "floor") value = m_renderSettings.floor;
        else if (tb.key == "reflection") value = m_renderSettings.reflection;
        else if (tb.key == "shadows") value = m_renderSettings.shadows;
        else if (tb.key == "ssao") value = m_renderSettings.ssao;
        else if (tb.key == "tone") value = m_renderSettings.tone;
        else if (tb.key == "fxaa") value = m_renderSettings.fxaa;
        else if (tb.key == "dof") value = m_renderSettings.dof;
        else if (tb.key == "glass") value = m_renderSettings.glass;
        else if (tb.key == "tex") value = m_renderSettings.textures;
        else if (tb.key == "lamps") value = m_renderSettings.lamps;
        else if (tb.key == "softbox") value = m_renderSettings.softboxes;
        else if (tb.key == "rt") value = m_renderSettings.raytrace;
        else if (tb.key == "denoise") value = m_renderSettings.denoise;
        else if (tb.key == "post") value = m_renderSettings.post;
        tb.box->setChecked(value);
    }

    {
        const QSignalBlocker b(m_rtFramesCombo);
        const int idx = m_rtFramesCombo->findData(m_renderSettings.rtFrames);
        if (idx >= 0)
            m_rtFramesCombo->setCurrentIndex(idx);
    }
    {
        const QSignalBlocker b(m_floorCombo);
        m_floorCombo->setCurrentIndex(m_renderSettings.floorColor == 1 ? 1 : 0);
    }
    {
        const QSignalBlocker b(m_envCombo);
        m_envCombo->setCurrentIndex(std::min(m_renderSettings.env, m_envCombo->count() - 1));
    }
    {
        const QSignalBlocker b0(m_postSlider);
        m_postSlider->setValue(static_cast<int>(m_renderSettings.postStrength * 100.0 + 0.5));
        const QSignalBlocker bc(m_contrastSlider);
        m_contrastSlider->setValue(static_cast<int>(m_renderSettings.postContrast * 100.0 + 0.5));
        const QSignalBlocker bl1(m_lampSlider);
        m_lampSlider->setValue(static_cast<int>(m_renderSettings.lampPower * 100.0 + 0.5));
        const QSignalBlocker bl2(m_lampHeightSlider);
        m_lampHeightSlider->setValue(static_cast<int>(m_renderSettings.lampHeight * 100.0 + 0.5));
        const QSignalBlocker bl3(m_domeSlider);
        m_domeSlider->setValue(static_cast<int>(m_renderSettings.dome * 100.0 + 0.5));
        const QSignalBlocker bsp(m_sbPowerSlider);
        m_sbPowerSlider->setValue(static_cast<int>(m_renderSettings.softboxPower * 100.0 + 0.5));
        const QSignalBlocker bsd(m_sbDistSlider);
        m_sbDistSlider->setValue(static_cast<int>(m_renderSettings.softboxDistance * 100.0 + 0.5));
        const QSignalBlocker bsa(m_sbAngleSlider);
        m_sbAngleSlider->setValue(static_cast<int>(m_renderSettings.softboxAngle + 0.5));
        const QSignalBlocker bsh(m_sbHeightSlider);
        m_sbHeightSlider->setValue(static_cast<int>(m_renderSettings.softboxHeight * 100.0 + 0.5));
        const QSignalBlocker b1(m_exposureSlider);
        const QSignalBlocker b2(m_sunAzSlider);
        const QSignalBlocker b3(m_sunElSlider);
        m_exposureSlider->setValue(static_cast<int>(m_renderSettings.exposure * 100.0 + 0.5));
        m_sunAzSlider->setValue(static_cast<int>(m_renderSettings.sunAzimuth));
        m_sunElSlider->setValue(static_cast<int>(m_renderSettings.sunElevation));
    }
    for (const auto& update : m_sliderLabels)   // the blockers above kept the labels from updating
        update();

    // Grey out what has no effect in the chosen environment.
    const bool studio = m_renderSettings.env == 1;
    for (QSlider* s : {m_sbPowerSlider, m_sbDistSlider, m_sbAngleSlider, m_sbHeightSlider})
        s->setEnabled(studio && m_renderSettings.softboxes);
    for (QSlider* s : {m_lampSlider, m_lampHeightSlider, m_domeSlider})
        s->setEnabled(studio);
    m_sunAzSlider->setEnabled(m_renderSettings.env == 0);
    m_sunElSlider->setEnabled(m_renderSettings.env == 0);
    for (const TechniqueBox& tb : m_techniqueBoxes)
    {
        if (tb.key == "softbox")
            tb.box->setEnabled(studio);
        else if (tb.key == "sky")
            tb.box->setEnabled(!studio);
    }
}

void MainWindow::setRenderMode(bool on)
{
    m_actionRender->setChecked(on);
}

void MainWindow::setCameraAngles(double azimuthDeg, double elevationDeg, double zoom)
{
    m_viewer->setCameraAngles(azimuthDeg, elevationDeg, zoom);
}

void MainWindow::setRenderOptions(const QString& spec)
{
    for (const QString& part : spec.split(',', Qt::SkipEmptyParts))
    {
        const QStringList kv = part.split('=');
        if (kv.size() == 2)
            m_renderSettings.set(kv[0].trimmed(), kv[1].toDouble());
    }
    applyRenderSettings();
}

bool MainWindow::saveImageTo(const QString& path, int scale)
{
    QString error;
    if (!m_viewer->saveImage(path, scale, error))
    {
        statusBar()->showMessage(error, 8000);
        return false;
    }
    statusBar()->showMessage(tr("Saved: %1").arg(path), 8000);
    return true;
}

void MainWindow::saveImageDialog()
{
    const QString path = QFileDialog::getSaveFileName(
        this, tr("이미지 저장"), QStringLiteral("render.png"), tr("PNG (*.png)"));
    if (path.isEmpty())
        return;

    if (!saveImageTo(path, m_scaleCombo->currentData().toInt()))
        QMessageBox::critical(this, tr("저장 실패"), tr("이미지를 저장하지 못했어요."));
}

void MainWindow::loadHdrDialog()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("HDRI 불러오기"), QString(), tr("Radiance HDR (*.hdr)"));
    if (path.isEmpty())
        return;

    QString error;
    if (!m_viewer->loadEnvironmentHdr(path, error))
    {
        QMessageBox::critical(this, tr("불러오기 실패"), error);
        return;
    }

    m_renderSettings = m_viewer->renderSettings();
    if (m_envCombo->count() < 3)
        m_envCombo->addItem(tr("HDRI 파일"));
    syncRenderPanel();
    statusBar()->showMessage(tr("HDRI: %1").arg(path), 5000);
}

namespace
{
struct DemoStep
{
    const char* key;      // technique switched on in this step (nullptr: nothing)
    const char* text;
};

const DemoStep kDemoSteps[] = {
    {nullptr, "0. 기본: 재질 색 + Phong 셰이딩"},
    {"pbr", "1. PBR 재질: 금속성·거칠기로 빛 반응을 물리적으로 계산"},
    {"tex", "2. 텍스처 맵: 연결된 색·노멀·러프니스 이미지"},
    {"ibl", "3. 환경 조명(IBL): 하늘 이미지를 광원으로 사용"},
    {"sky", "4. 하늘 배경(Skybox)"},
    {"floor", "5. 스튜디오 바닥"},
    {"coat", "6. 클리어코트: 도장과 바닥에 투명 코팅층"},
    {"glass", "7. 유리창: 진한 선팅 + 거울처럼 매끈한 코팅"},
    {"lamps", "8. 램프 발광"},
    {"reflection", "9. 바닥 반사"},
    {"shadows", "10. 그림자: 태양 방향 투영 + 접지 그림자"},
    {"ssao", "11. SSAO: 틈새와 접지면 어둡게"},
    {"tone", "12. 톤 매핑(ACES): 영화 같은 색감"},
    {"fxaa", "13. FXAA: 경계선 부드럽게"},
    {"post", "14. 시네마틱 후처리: 블룸·비네팅·색수차·그레인"},
    {"rt", "15. 레이트레이싱: 진짜 반사·그림자·전역조명 (프레임이 쌓이며 선명해져요)"},
};
}

void MainWindow::startBuildUpDemo()
{
    if (m_demoTimer.isActive())
    {
        m_demoTimer.stop();
        m_demoButton->setText(tr("기법 하나씩 켜 보기"));
        m_demoLabel->setText(tr("중단했어요."));
        return;
    }

    m_actionRender->setChecked(true);

    for (const char* key : {"pbr", "tex", "coat", "glass", "lamps", "ibl", "sky", "floor", "reflection", "shadows", "ssao", "tone", "fxaa", "dof", "post", "rt"})
        m_renderSettings.set(QString::fromLatin1(key), 0.0);
    m_renderSettings.env = 1;
    applyRenderSettings();

    m_demoStep = 0;
    m_demoLabel->setText(tr(kDemoSteps[0].text));
    m_demoButton->setText(tr("중단"));
    m_demoTimer.start();
}

void MainWindow::stepBuildUpDemo()
{
    ++m_demoStep;
    const int count = static_cast<int>(sizeof(kDemoSteps) / sizeof(kDemoSteps[0]));
    if (m_demoStep >= count)
    {
        m_demoTimer.stop();
        m_demoButton->setText(tr("기법 하나씩 켜 보기"));
        return;
    }

    if (kDemoSteps[m_demoStep].key)
        m_renderSettings.set(QString::fromLatin1(kDemoSteps[m_demoStep].key), 1.0);
    m_demoLabel->setText(tr(kDemoSteps[m_demoStep].text));
    applyRenderSettings();
}

void MainWindow::rebuildPartList()
{
    const QSignalBlocker blocker(m_partList);
    m_partList->clear();

    for (int i = 0; i < m_viewer->partCount(); ++i)
    {
        auto* item = new QListWidgetItem(
            tr("%1  (%2 tris)")
                .arg(m_viewer->partName(i))
                .arg(m_viewer->partTriangleCount(i)));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(m_viewer->isPartVisible(i) ? Qt::Checked : Qt::Unchecked);
        m_partList->addItem(item);
    }
}

void MainWindow::syncPartChecks()
{
    const QSignalBlocker blocker(m_partList);
    for (int i = 0; i < m_partList->count(); ++i)
        m_partList->item(i)->setCheckState(m_viewer->isPartVisible(i) ? Qt::Checked : Qt::Unchecked);
}

void MainWindow::openStlFile()
{
    openMeshFile(tr("STL Files (*.stl)"));
}

void MainWindow::openObjFile()
{
    openMeshFile(tr("OBJ Files (*.obj)"));
}

void MainWindow::openFbxFile()
{
    openMeshFile(tr("FBX Files (*.fbx)"));
}

void MainWindow::openMeshFile(const QString& filter)
{
    const QString fileName = QFileDialog::getOpenFileName(
        this,
        tr("Open Mesh File"),
        QString(),
        filter);

    if (fileName.isEmpty())
        return;

    loadFile(fileName);
}

bool MainWindow::loadFile(const QString& fileName)
{
    QString errorMessage;
    QStringList partNames;
    QStringList notes;
    QVector<MaterialInfo> materials;

    vtkSmartPointer<vtkAlgorithm> pipeline;
    if (QFileInfo(fileName).suffix().compare(QLatin1String("fbx"), Qt::CaseInsensitive) == 0)
        pipeline = FbxLoader::load(fileName, partNames, materials, errorMessage, &notes);
    else
        pipeline = MeshLoader::loadPipelineFromFile(fileName, errorMessage);

    if (!pipeline)
    {
        QMessageBox::critical(this, tr("Open Failed"), errorMessage);
        return false;
    }

    if (!m_viewer->loadMesh(pipeline, partNames, materials))
    {
        QMessageBox::critical(this, tr("Open Failed"),
                              tr("Failed to display the selected mesh."));
        return false;
    }

    // Every file opens in the lit view (files without materials get a default one).
    m_actionColorMaterial->setChecked(true);
    m_viewer->setColorMode(VtkViewerWidget::ColorMode::Material);

    QString message = tr("Loaded: %1").arg(fileName);
    if (!notes.isEmpty())
        message += QStringLiteral("   |   ") + notes.join(QStringLiteral("   |   "));
    statusBar()->showMessage(message, 15000);
    setWindowTitle(tr("Qt VTK Brush Viewer - %1").arg(fileName));
    return true;
}

void MainWindow::setSurfaceMode()
{
    if (m_viewer)
        m_viewer->setSurfaceMode();
}

void MainWindow::setSurfaceWithEdgesMode()
{
    if (m_viewer)
        m_viewer->setSurfaceWithEdgesMode();
}

void MainWindow::setWireframeMode()
{
    if (m_viewer)
        m_viewer->setWireframeMode();
}

void MainWindow::resetCamera()
{
    if (m_viewer)
        m_viewer->resetCamera();
}

void MainWindow::toggleBrushMode(bool checked)
{
    if (m_viewer)
        m_viewer->setBrushMode(checked);

    statusBar()->showMessage(
        checked ? tr("Brush mode enabled") : tr("Brush mode disabled"),
        3000);
}

void MainWindow::deleteBrushSelection()
{
    if (m_viewer)
        m_viewer->deleteBrushSelection();
}

void MainWindow::clearBrushSelection()
{
    if (m_viewer)
        m_viewer->clearBrushSelection();
}

void MainWindow::onBrushRadiusChanged(double value)
{
    if (m_viewer)
        m_viewer->setBrushRadiusPixels(value);
}
