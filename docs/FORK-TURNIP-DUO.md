# 포크: Turnip 드라이버 선택 (단일 화면판, Retroid Pocket Duo)

이 포크의 단일 화면 앱(`editions/single-screen`)에서는 게임이 쓸 Vulkan 드라이버를 고를 수 있습니다.

## 앱에서

설정 > Performance > **Graphics driver**

| 값 | 동작 |
|---|---|
| Automatic (기본) | Adreno 722(Retroid Pocket Duo)에서는 Turnip을 씁니다. 내장 드라이버가 있으면 그것을, 없으면 가져온 드라이버를 씁니다. 다른 GPU는 시스템 드라이버를 씁니다. |
| System (Qualcomm) | 기기의 기본 드라이버를 씁니다. |
| Built-in Turnip | APK에 넣은 드라이버를 씁니다. |
| Your Turnip driver | 직접 가져온 드라이버를 씁니다. |

- 이 줄에서 **A**(또는 탭)를 누르면 Turnip 드라이버 `.zip`을 가져옵니다. AdrenoTools 형식(`meta.json` + `.so`)이고, `Turnip-Duo-v7.5.zip` 같은 파일입니다. 가져온 파일은 `files/turnip/custom/`에 저장됩니다.
- 바꾼 값은 다음 게임 시작부터 적용됩니다.
- 이 줄의 도움말에 지난번 시작 때 실제로 쓰인 드라이버가 표시됩니다.
- Turnip으로 시작했다가 처음 몇 초 안에 게임이 멈추면, 그 드라이버는 다음 시작부터 시스템 드라이버로 대체됩니다. 설정을 다시 저장하거나 드라이버를 새로 가져오면 다시 시도합니다.
- 게임 코드에 드라이버 전환 지점(`recomp_vk_loader_v1`)이 없으면 Turnip을 쓸 수 없습니다. 이때 도움말이 1.3.0 빌더로 게임 코드를 다시 빌드하라고 알려줍니다.

### Mesa 옵션 (선택)

`files/settings/turnip-env.txt`에 한 줄에 하나씩 `NAME=VALUE`를 적으면, 드라이버를 열기 전에 그 값이 적용됩니다.

- 이름이 `TU_`, `FD_`, `IR3_`, `MESA_`로 시작하는 것만 받습니다. 예: `TU_DEBUG=...`
- Mesa 셰이더 캐시는 따로 정하지 않으면 `files/turnip/shader-cache`에 저장됩니다.

## 빌드

```
cd editions/single-screen/android
./gradlew :app:assemblePublic                                   # 내장 드라이버 없이 (앱에서 가져오기)
./gradlew :app:assemblePublic -PturnipDriver=/path/Turnip-Duo-v7.5.zip   # 내장 드라이버 포함
```

빌드 옵션:

- `-PturnipDriverSha256=<hex>`: 내장 드라이버의 해시를 고정합니다. 다른 파일이 들어가면 빌드가 멈춥니다.
- `-PturnipAuto=a722|a730|a722,a730|none`: Automatic이 Turnip을 켤 GPU를 정합니다. 기본값은 `a722`입니다.

GitHub Actions의 **build single-screen APK (fork)** 워크플로를 실행해도 APK를 만들 수 있습니다.

- 저장소 시크릿 `FP_SIGNING_KEY_PEM`과 `FP_SIGNING_CERT_DER_B64`를 넣어 두면 그 키로 서명합니다.
- 지금 설치된 앱과 **같은 키**로 서명해야 앱을 지우지 않고 덮어 설치할 수 있습니다. 앱을 지우면 세이브도 지워집니다.
