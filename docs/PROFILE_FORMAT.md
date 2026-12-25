# 프로파일 형식 (`.sfim`, 버전 1)

첫 줄 `SFIMPROFILE <CRC32(본문)>`, 다음 줄부터 UTF-8 JSON.
- 메타: name, category, library, engineVersion, formatVersion, hammered, sustaining, lowestUndamped, quality
- `mechanical[9]`: keyOff(amp,Hz,T60), pedal(…), thump(…)
- `space[4]`: reverbT60, damping, mix, width
- `body[][3]`: Hz, Q, gain
- `notes[]`: key, vel, rr, `tone[8]`(f1,B,strings,detune,attackMs,releaseT60,noiseT60,confidence),
  `noise[8]`, `partials[≤64][6]`(amp,cents,T60fast,T60slow,slowMix,phase)

불러올 때 무결성·버전·값 범위를 검사합니다. 오디오 데이터 필드는 없습니다.
CRC는 손상 검출용이며 위조 방지용이 아닙니다.
