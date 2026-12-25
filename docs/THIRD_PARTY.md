# 외부 의존성

| 구성 | 버전 | 라이선스 | 비고 |
|---|---|---|---|
| JUCE | 8.0.13 (`7c9d3783…`) | AGPLv3 또는 JUCE 8 상용 | https://juce.com/legal/juce-8-licence/ |
| ASIO SDK 헤더 | JUCE에 포함 | GPLv3 또는 Steinberg 독점 라이선스 | Standalone만 사용, 이 프로젝트는 GPLv3 선택. 상용 JUCE 라이선스로 배포하려면 Steinberg 계약 필요. ASIO는 Steinberg 상표 |
| VST3 SDK | JUCE에 포함된 사본 | MIT (Steinberg, 2025) | VST는 Steinberg 상표 |
| FLAC, Ogg Vorbis | JUCE에 포함 | BSD 계열 | 계측 시 디코딩 |
| NCW 형식 설명 (monomadic/ncw) | 참고만 | MIT 또는 Apache-2.0 | 형식 문서를 참고해 C++로 새로 작성. 코드·시험 파일은 포함 안 함. https://github.com/monomadic/ncw |
| pluginval | 1.0.4 (CI에서만, 해시 고정) | GPLv3 | 배포물에 포함 안 함 |

상업 배포 전에 각 라이선스 원문을 직접 확인하십시오. 법률 자문이 아닙니다.
