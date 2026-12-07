# AutoGraphics_VTK — VTK를 이용한 사실적 자동차 렌더링

Qt + VTK 메시 뷰어 **Rabit**에 사실적 렌더링 기능을 더한 프로젝트입니다.
자동차 FBX 모델의 재질 · 텍스처를 살려 스튜디오 사진 같은 이미지를 만들고, 렌더링 기법을 하나씩 켜고 끄며 효과를 비교할 수 있습니다.

| 분류 | 내용 |
| --- | --- |
| 모델 | STL / OBJ, FBX (Assimp): 파트 이름 병합, 재질 · 텍스처 연결 |
| 재질 | PBR(금속성 · 거칠기), 도장 클리어코트, 유리(창 선팅 / 램프 렌즈), 램프 발광 |
| 조명 | 환경 조명(IBL: 스튜디오 / 낮 하늘 / HDR 파일), 천장 조명, 코너 소프트박스 |
| Move 모드 (실시간) | 바닥 반사, 투영 그림자, SSAO, ACES 톤 매핑, FXAA, 시네마틱 후처리 |
| Render 모드 (고품질) | OSPRay 경로 추적(프레임 누적), 피사계 심도, Intel OIDN 디노이저 |
| 기존 Rabit 기능 | 브러시로 면 선택 · 삭제, Surface / Wireframe 보기 |

## 빌드

### 1. 필요한 것

| 항목 | 필수 | 확인한 버전 | 비고 |
| --- | --- | --- | --- |
| Visual Studio 2022 (C++ 데스크톱 개발) | 필수 | 17.x, x64 | |
| CMake | 필수 | 3.25 이상 | Qt 설치에 포함된 CMake도 사용 가능 |
| Qt (Widgets, msvc2022_64) | 필수 | 6.10.3 | |
| VTK (`GUISupportQt` 포함) | 필수 | 9.6 | |
| Assimp | 선택 | 5.x | 있으면 **FBX 열기** 지원 |
| VTK `RenderingRayTracing` 모듈 + OSPRay | 선택 | OSPRay 3.2.0 | 있으면 **Render 모드 레이트레이싱** 지원 |
| FBX 모델 | 선택 | Unreal Engine 5.7~5.8 | 본 프로젝트에서 사용한 FBX 파일 |

선택 항목이 없어도 빌드는 됩니다. 이때 CMake가 경고를 출력하고 해당 기능만 빠집니다.

- Assimp가 없으면: `Assimp not found: building without FBX support`
- VTK가 RenderingRayTracing 없이 빌드됐으면: `ray tracing disabled`
- FBX 모델은 다음 페이지에서 구매 가능: https://www.fab.com/listings/60ae1471-b87a-4f85-a720-2c45ea55487a

### 2. 설정 (configure)

각 라이브러리의 **설치 폴더**를 `CMAKE_PREFIX_PATH`에 `;`로 이어서 넘깁니다. 아래 경로는 예시이므로 자기 PC의 경로로 바꿉니다.

```bat
cmake -S . -B out/build/vs -G "Visual Studio 17 2022" -A x64 ^
  -DCMAKE_PREFIX_PATH="D:/dev/vtk/vtk-install;D:/dev/Qt/6.10.3/msvc2022_64;D:/dev/assimp/assimp-install"
```

설정이 잘 되면 아래 두 줄이 보입니다.

```
-- VTK RenderingRayTracing found: OSPRay ray tracing enabled
-- Assimp found: FBX support enabled
```

> 매번 경로를 적기 번거로우면 저장소 루트에 `CMakeUserPresets.json`을 만들어 두고 `cmake --preset local-vs`로 설정할 수 있습니다.
> (`CMakePresets.json`의 `base` 프리셋에 적힌 경로는 다른 PC 기준이라 그대로는 맞지 않습니다.)
>
> ```json
> {
>   "version": 6,
>   "include": [ "CMakePresets.json" ],
>   "configurePresets": [
>     {
>       "name": "local-vs",
>       "inherits": "base",
>       "generator": "Visual Studio 17 2022",
>       "architecture": { "value": "x64", "strategy": "set" },
>       "binaryDir": "${sourceDir}/out/build/${presetName}",
>       "cacheVariables": {
>         "CMAKE_PREFIX_PATH": "D:/dev/vtk/vtk-install;D:/dev/Qt/6.10.3/msvc2022_64;D:/dev/assimp/assimp-install"
>       }
>     }
>   ]
> }
> ```

### 3. 빌드

```bat
cmake --build out/build/vs --config RelWithDebInfo --parallel
```

실행 파일: `out/build/vs/RelWithDebInfo/Rabit.exe`

### 4. 실행 준비 (DLL 경로)

실행할 때 VTK · Qt · OSPRay의 `bin` 폴더가 `PATH`에 있어야 합니다. 없으면 DLL을 찾지 못해 바로 종료됩니다.
(Assimp를 정적 라이브러리로 빌드했다면 Assimp 경로는 필요 없습니다. DLL로 빌드했다면 그 `bin` 폴더도 추가합니다.)

```bat
set PATH=D:\dev\vtk\vtk-install\bin;D:\dev\Qt\6.10.3\msvc2022_64\bin;D:\dev\ospray\extract\ospray-3.2.0.x86_64.windows\bin;%PATH%
out\build\vs\RelWithDebInfo\Rabit.exe
```

## 실행

```bat
Rabit.exe model.fbx
```

- 오른쪽 렌더링 패널에서 기법을 켜고 끄고, 조명 · 노출 · 후처리 세기를 조절합니다.
- **Move** 모드(기본)는 실시간 래스터 + 후처리, **Render** 모드는 레이트레이싱으로 한 장을 뽑습니다.
- 카메라: Z축 고정 턴테이블, 우클릭 + WASD / QE 플라이 카메라

### 명령줄 렌더

UI 없이 같은 설정으로 이미지를 저장할 수 있습니다.

```bat
Rabit.exe model.fbx --set env=1,floorcolor=0,rtframes=64 --cam -70,11,1.4 --size 1500,800 --save out.png
```

| 옵션 | 뜻 |
| --- | --- |
| `--set k=v,...` | 렌더링 설정 (아래 키) |
| `--cam az,el[,zoom]` | 카메라 방위각 · 고도(도), 확대 배율 |
| `--size w,h` | 창 크기 |
| `--save file.png` | 저장 후 종료 (기본은 Render 모드 화면) |
| `--move` | `--save`와 함께: Move 모드 화면으로 저장 |
| `--render` | Render 모드로 시작 |
| `--scale n` / `--delay s` | 저장 배율 / 저장 전 대기 시간(초, 기본 6) |

설정 키: `pbr coat ibl sky floor floorcolor reflection shadows ssao tone fxaa dof glass tex lamps softbox rt rtframes denoise post poststrength contrast env exposure lamp lampheight dome sbpower sbdist sbangle sbheight az el`
(켜고 끄는 키는 `1` / `0`, `env`는 0 = 낮 하늘, 1 = 스튜디오, 2 = HDR 파일)

## 코드 구조

```
src/
  app/       main.cpp — 명령줄 옵션
  ui/        MainWindow — 렌더링 패널 · Parts 패널 · 툴바
  viewer/    VtkViewerWidget — 카메라, 화면 모드, 레이트레이싱 누적
  io/        MeshLoader (STL/OBJ), FbxLoader (Assimp → VTK 메시 + 재질 정보)
  render/    RenderEffects — 장면 · 재질 · 조명 · 렌더 패스 구성
             RenderSettings — 기법 on/off와 수치 (UI · CLI 공용)
             PostFxPass — 블룸 · 비네팅 · 색 보정 · 색수차 · 그레인 셰이더
             ProceduralTextures — 환경 이미지 생성
             TextureLoader — 텍스처 · ORM 맵 로드
  brush/ mesh/ utils/  — 기존 Rabit 편집 기능
```

자동차 모델(FBX)은 포함하지 않았습니다. `sample_stl_obj/`에 간단한 STL 샘플이 있습니다.
