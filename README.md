# SFIM — 샘플 없는 악기 계측·합성 플랫폼

Windows x64용 Standalone 앱과 VST3 악기입니다. 연주할 때 PCM·샘플·웨이브테이블·IR을 전혀 쓰지 않고,
숫자로만 된 Instrument Profile(`*.sfim`)을 C++20 DSP로 실시간 합성합니다.

## 처음 푸시하기
ZIP을 푼 폴더(이 README가 있는 곳)에서, GitHub에 만든 **빈 저장소** 주소를 넣어 실행합니다.

```
git init -b main
git add .
git commit -m "Initial import"
git remote add origin https://github.com/<계정>/<저장소>.git
git push -u origin main
```

웹 업로드는 `.github` 폴더가 빠지기 쉬우므로 git 또는 GitHub Desktop을 권장합니다.
푸시하면 Actions의 `windows-ci`(빌드·테스트·VST3 검증·성능·Artifact)와 `validation`(Scalar, ASan)이 시작됩니다.
결과물은 `windows-ci` 실행 화면의 Artifact `SFIM-windows-x64`입니다. `v1.0.0` 같은 태그를 푸시하면 초안 Release가 생깁니다.

## 현재 검증 상태 (중요)
| 항목 | 상태 |
|---|---|
| 코어 빌드·자동 테스트 37개 (Linux GCC 13) | 통과 |
| AddressSanitizer/UBSan(전체), ThreadSanitizer(합성·통합) (Linux) | 통과 |
| Standalone·VST3 빌드, pluginval 1.0.4 강도 8 (Linux) | 통과 |
| 코어·테스트·MME 코드의 Windows 교차 컴파일 (MinGW) | 컴파일 성공, 실행은 못 함 |
| **MSVC 빌드, GitHub Runner** | **미검증 — 첫 푸시에서 확인** |
| **실제 Windows 오디오·MIDI 장치, DAW** | **미검증** |
| **청감 평가, 실제 녹음 라이브러리 계측** | **미실시** |

기본 악기는 녹음을 계측한 것이 아니라 **수식으로 설계한** 프로파일입니다. 실제 피아노와 같은 음질이라고 주장하지 않습니다.
기능별 상태와 한계는 [docs/FEATURE_MATRIX.md](docs/FEATURE_MATRIX.md)에 있습니다.

## 사용
- **Play**: 악기, 파라미터 15개, 폴리포니 64/128/256/384, MIDI 채널, 건반, 레벨 미터, CPU.
- **Presets**: 검색·카테고리·즐겨찾기·복제·이름 변경·삭제·가져오기·내보내기.
- **Measurement Studio**: 폴더 선택 → 매핑 확인·수정 → Start → 품질 보고서 → Register preset.
- **Audio / MIDI** (Standalone): WASAPI Shared/Exclusive, Windows MME, 장치·샘플레이트·버퍼, MIDI 입력.

## 라이선스
JUCE 8을 AGPLv3로 사용하므로 이 프로젝트도 [AGPL-3.0-or-later](LICENSE)입니다. 비공개 소스로 배포·판매하려면
JUCE 상용 라이선스가 필요합니다. [docs/THIRD_PARTY.md](docs/THIRD_PARTY.md) 참고.
