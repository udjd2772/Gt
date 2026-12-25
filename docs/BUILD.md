# 빌드
GitHub Actions가 기본 빌드 환경입니다(`windows-2022`, VS 2022, x64). 개인 PC는 필요 없습니다.

```
./scripts/build.ps1 -Preset windows-release   # 또는 windows-debug / windows-scalar / windows-asan
```
JUCE는 CMake가 고정 커밋(8.0.13)으로 내려받습니다. 코어만: `-DSFIM_BUILD_APP=OFF`.
