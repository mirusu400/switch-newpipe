# Playback

## 챕터, 협찬 구간, 음량

첫 프레임 이후 별도 스레드에서 챕터와 선택적 SponsorBlock 정보를 가져온다. 플레이어 종료 시 요청을 취소하고 작업이 끝나기를 기다린다. 챕터 탐색과 협찬 건너뛰기는 버퍼 범위를 확인한다. 라이브 영상에서는 비활성화한다.

HLS의 YT-EXT-ABSOLUTE-LOUDNESS가 있으면 −14 LUFS 초과분을 줄인다. 없으면 playerConfig의 loudnessDb를 사용한다. mpv 0.36의 세제곱 음량 곡선을 반영해 출력에만 적용한다.

## 화질 변경과 탐색

화질을 바꾸면 직전 화질, 재생 위치, 일시정지 여부, 볼륨, 속도와 자막을 보관한다.
새 스트림의 첫 프레임 전에 로딩이 실패하면 직전 설정으로 한 번 다시 연다.
재생 위치 복구는 스트림이 허용하는 탐색 범위 안에서만 가능하다.
첫 프레임 이후의 네트워크 오류에는 기존 대체 스트림 처리 방식을 사용한다.

탐색 미리보기가 끝나고 다음 영상 안내가 실제로 그려진 뒤에만 A와 B가 다음 영상 재생과 취소로 바뀐다.

## 현재 상태

재생 코드는 이미 연결되어 있다. 현재 앱은 Borealis UI에서 재생 요청을 큐에 넣고, UI를 빠져나온 뒤 Switch 전용 SDL2/mpv 플레이어를 실행한다.

## 현재 재생 구조

1. 목록에서 `A`로 영상 선택
2. `PlaybackRequest` 생성
3. Borealis 종료
4. `SwitchPlayer` 실행
5. YouTube URL이면 `YouTubeResolver`로 playable stream 해석
6. mpv 재생
7. `B`로 확인창을 열고 종료를 선택하면 Borealis 재시작

## 입력

- 목록 화면
  - `A`: 바로 재생
  - `Y`: 상세 정보
- 플레이어 화면
  - `A`: 일시정지 / 재개
  - `B`로 종료 확인창 열기. 기본 선택은 계속 시청이다. 좌우로 선택하고 `A`로 확인하거나 `B`로 취소한다. 일반 영상은 창이 열리면 멈추고 취소 시 직전 상태로 돌아간다. 라이브는 계속 재생한다.
  - `위 / 아래`: 볼륨
  - `좌 / 우`: 10초 이동
  - `LB / RB`: 60초 이동
  - `X`로 설정 열기, `Y`로 재생 정보 고정 또는 해제

## 현재 해석 전략

### 1. 일반 direct URL

- 바로 재생
- 필요 시 캐시 브리지 사용

### 2. YouTube URL

- Android `youtubei/v1/player`로 기본 playable format 조회
- HD 모드는 720p 또는 1080p를 목표로 HLS 마스터 목록을 조회한다.
- 현재 최신 코드 기준 우선순위
  1. 일반 영상은 선택된 해상도의 미디어 목록을 mpv에 직접 전달한다. 오디오가 분리된 경우 선택한 언어의 목록을 libmpv의 `audio-files` 배열로 함께 연다. 라이브 및 트랙 선택이 불확실한 경우에는 마스터 목록을 유지한다.
  2. HLS가 없으면 tokenless Android VR 720p AVC/AAC direct URL을 UMP로 재생
  3. Android VR/UMP가 실패하면 progressive `itag18`(`ratebypass=yes`, 360p)
  - 마스터 목록을 열 때 선택한 비트레이트와 오디오 언어를 mpv에 지정한다.
  - 대체 스트림이 있으면 일반 HD HLS의 파일 로드 대기 한도는 12초다. 그 밖의 경로는 기존 30초를 유지한다. 이 시간은 URL 해석 완료 후 mpv의 파일 열기 요청부터 계산한다.

> **YouTube 스트림 차단 주의 (2026-06 이후):** `ratebypass=yes`가 없는
> `c=ANDROID` googlevideo `videoplayback` URL(=720p adaptive)은 초기 버스트
> (~6-13MB, itag136 기준 약 1분 분량)만 주고 그 뒤 **모든 요청을 HTTP 403으로
> 하드 차단**한다. 그래서 단일 GET이든 `&range=` 청크든 버스트 이후를 못 받고
> **~1:04에서 멈춘다** (issue #5). 현재는 일반 GET 대신 tokenless `ANDROID_VR`
> URL을 UMP POST로 1MiB씩 받고 envelope의 MEDIA만 캐시에 써서 이 제한을 우회한다.

### 3. Tokenless Android VR UMP adaptive stream

- `/sw.js_data`의 서버 발급 WEB visitorData를 Android VR player 요청에 사용한다.
- player 요청에 `serviceIntegrityDimensions.poToken`을 넣지 않고, video/audio URL에도
  `pot` query parameter를 추가하지 않는다.
- 영상과 오디오를 각각 1MiB UMP range POST로 받고 type 21 MEDIA를 캐시에 기록한다.
- UMP redirect와 StreamProtectionStatus를 검사한다.
- WebApplet을 사용하지 않으므로 브라우저 제한이나 title whitelist의 영향을 받지 않는다.

### 4. Progressive stream

- `switchcache://` 커스텀 프로토콜 사용
- 백그라운드 다운로드 + mpv 읽기 브리지
- 긴 영상도 전체 다운로드 완료까지 기다리지 않고 재생 시작 가능
- `ratebypass=yes`가 있으면 단일 GET으로 직접 다운로드 (면역, 끝까지 재생됨)
- `ratebypass`가 없는 일반 Android googlevideo GET은 신뢰하지 않는다. 720p는 위 UMP
  경로를 사용하고, 실패하면 `ratebypass=yes` progressive로 전환한다.

## 로딩 UI

재생 준비 중에는 검은 화면 대신 progress circle과 상태 문구를 표시한다.

예시 상태:

- `RESOLVING YOUTUBE STREAM`
- `REQUESTING 720P HLS STREAM`
- `REQUESTING 720P UMP STREAM`
- `OPENING MEDIA STREAM`
- `DOWNLOADING VIDEO DATA`
- `BUFFERING FIRST FRAME`

## 재생 OSD

NanoVG와 Switch 시스템 글꼴로 제목, 재생 상태, 화질, 시각, 버퍼 범위, 볼륨과 배속을 표시한다. 처음 재생하거나 조작하면 잠시 나타나고 일시정지 중에는 유지된다. `Y`로 고정할 수 있다. 재생 중 캐시 대기나 탐색이 350ms 이상 지속되면 중앙에 회전 표시가 뜬다.

- `X`로 설정을 연다. 위아래로 항목을 선택하고 좌우로 값을 변경한다. `A`는 적용, `B`는 취소다.
- 화질은 자동과 해당 영상에서 제공되는 1080p, 720p, 360p 중 고른다. 변경하면 영상을 다시 열고 이전 위치로 이동을 시도한다. 앱의 전역 기본 화질은 그대로 유지한다.
- 배속은 0.5배부터 2배까지 0.25배 단위다. 자막은 영상에 제공되는 WebVTT 트랙을 선택할 때만 받아온다.
- 일반 영상은 30초 간격과 종료 시에 시청 위치를 저장한다. 다시 열 때 저장 위치로 이동할 수 없는 경우 안내한다. [이어보기와 대기열](playback-queue.md)에 저장 규칙이 있다.
- 다음 영상이 있으면 마지막 8초에 제목을 표시한다. 짧은 영상은 길이의 절반 이내에 표시한다. `A`는 즉시 재생, `B`는 이 영상의 자동재생 취소다. 이후 `B`는 다시 종료 확인을 연다.

## 시간 이동 (seek)

`좌 / 우` 10초, `LB / RB` 60초다. 좌우를 400ms 이상 누르면 이동할 위치를 미리 보고 놓을 때 한 번만 탐색한다. 2초 후 30초, 4초 후 60초 단위로 가속한다. YouTube 스토리보드가 있으면 해당 구간의 이미지 시트를 비동기로 요청한다. 로딩 중이거나 이미지가 없으면 시각만 표시한다. 경로마다 이동 가능한 범위가 다르다.

### HLS / manifest 경로

mpv가 세그먼트를 직접 가져오므로 전체 구간 이동이 된다. 브리지를 쓰지 않으니
별도 제한도 걸지 않는다.

### 스트림 브리지 경로 (progressive / UMP)

브리지는 다운로드를 캐시 파일에 순차적으로 쌓는다. `switchcache` stream callback의
`seek_fn`은 **이미 받아둔 바이트 안에서만** 성공하고, 그 밖은 거절한다. 다운로더가
앞으로만 진행하기 때문에, 아직 안 받은 위치를 기다리면 남은 다운로드가 끝날 때까지
demuxer가 멈춰버린다.

- `clen`으로 총 크기를 알 때는 `받은 바이트 / 총 바이트`를 시간으로 환산해서
  버퍼 끝 2초 앞까지만 이동을 허용한다. 가변 비트레이트에서는 근사치다.
- 분리된 오디오 트랙이 있으면 video / audio 중 더 느린 쪽 비율을 쓴다. 이동 지점이
  두 캐시 안에 모두 들어와야 한다.
- 앞으로 이동이 버퍼 끝에 막히면 이동하지 않고 OSD에 `BUFFERED TO mm:ss`를 띄운다.
- 라이브는 이동하지 않는다.

`size_fn`은 일부러 null로 둔다. byte offset 이동에는 총 크기가 필요 없고, 크기를
알려주면 fragmented MP4에서 ffmpeg `mov_read_mfra()`가 fragment index를 찾으려고
파일 끝으로 이동한다. 부분만 받은 캐시 파일에서 절대 줄 수 없는 offset이 바로 그
파일 끝이다.

> **회귀 시 확인 순서:** 재생 자체가 깨지면 `stream_open`의 `seek_fn`을 다시
> `nullptr`로 돌려 seek만 끄면 이전 동작으로 복귀한다. 720p UMP 경로가 실기에서
> 검증된 경로라 이 순서를 지킬 것.

## 로그

- Switch: `sdmc:/switch/switch_newpipe.log`
- FTP 예시: `ftp://192.168.1.16:5000/switch/switch_newpipe.log`

## 현재 제한

- 브리지 경로의 seek은 이미 받아둔 구간 안에서만 된다
- 화질 전환은 스트림을 다시 연다. 캐시 범위 밖의 시청 위치는 복원하지 못할 수 있다.
- tokenless Android VR UMP는 실기에서 71,936,808 B video와 8,565,660 B audio 전체 완료
- 라이브/장시간 스트림의 예외 처리 강화가 더 필요
- 플레이어 OSD는 들어갔지만 실기 UI 튜닝은 아직 필요하다
