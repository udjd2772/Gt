# 아키텍처

```
라이브러리 ─► MeasurementEngine ─► InstrumentProfile(숫자) ─► SynthesisEngine ─► 출력
                                     ▲ PresetLibrary             ▲ MIDI, Parameters
```
- `sfim_core` (JUCE 비의존): `Core, DSP, Effects, MIDI, Profiles, Presets, VoiceManager, SynthesisEngine, MeasurementEngine`
- `VST3/PluginProcessor`: 플러그인과 Standalone이 공유하는 유일한 프로세서. `GUI/`가 그 편집기.
- `Standalone/`, `Audio/`: 장치 관리와 MME.

두 엔진은 `InstrumentProfile`로만 연결되며 원본 PCM은 넘어가지 않습니다.

## 스레드
| 스레드 | 역할 |
|---|---|
| 오디오 | `Engine::process` — 엔진 내부는 할당·잠금·파일 접근 없음 (할당은 테스트로 확인) |
| RealtimePool 작업자 | 보이스 렌더. (epoch, index) CAS로 작업 분배 |
| 메시지/호스트 | 프로파일 교체, 상태 저장 (mutex는 여기서만) |
| 계측 작업자 | 파일 단위 병렬 분석 |

프로파일 교체는 `pending → current → retired` 원자 포인터로 넘기고, 해제는 제어 스레드가 합니다.
