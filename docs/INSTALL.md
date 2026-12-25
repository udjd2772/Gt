# 설치 (Windows 10/11, x64)

ZIP을 원하는 곳에 풀면 `SFIM` 폴더가 생깁니다. 설치 프로그램은 없습니다.

## Standalone
`Standalone\SFIM Instrument.exe`를 실행합니다.

### 지연 줄이기 (Audio / MIDI 탭)
- 처음 실행하면 `Windows Audio (Low Latency Mode)`와 작은 버퍼를 고릅니다. 이전 설정이 있으면 그대로 둡니다.
- 오디오 인터페이스에 ASIO 드라이버가 있으면 `ASIO`가 보통 가장 낮습니다.
- 소리가 끊기거나 `xruns`가 늘면 버퍼를 한 단계 키우십시오.
- 표시되는 `output latency`는 드라이버가 알려 주는 값이며 실측값이 아닙니다.

### 콘탁트용 샘플 계측 (Standalone·VST3 공통)
라이브러리의 `Samples` 폴더처럼 `.ncw`/`.wav` 파일이 낱개로 들어 있는 폴더를 고릅니다.
`.nkx`에 묶여 있거나 암호화된 라이브러리는 읽을 수 없습니다. 건반이 `auto`로 표시된 파일은
계측할 때 소리에서 판별합니다. 결과는 로그에서 확인하십시오.

## VST3
`VST3\SFIM Instrument.vst3` **폴더 전체**를 `C:\Program Files\Common Files\VST3\`에 복사한 뒤(관리자 권한 필요), DAW에서 플러그인을 다시 검색합니다.

## Windows 경고
실행 파일에 코드 서명이 없어 처음 실행할 때 SmartScreen 경고가 나올 수 있습니다.
이 저장소의 Release 또는 Actions에서 직접 받은 파일인지 확인한 경우에만 "추가 정보" → "실행"을 선택하십시오.

## 사용자 악기
계측해서 등록한 악기는 `%APPDATA%\SFIM\Instruments`에 저장됩니다. 업데이트하거나 삭제해도 남으므로, 완전히 지우려면 이 폴더도 삭제합니다.

## 확인되지 않은 것
실제 오디오·MIDI 장치와 DAW별 동작은 자동 검증 대상이 아닙니다. 상세 내용은 `FEATURE_MATRIX.md`를 보십시오.
