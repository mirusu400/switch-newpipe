# Switch-NewPipe

![preview2](./docs/preview2.jpg)
![preview1](./docs/preview1.jpg)

Switch-NewPipe는 NewPipe 스타일을 참고한 닌텐도 스위치 CFW 홈브류 YouTube 앱이다.  
이 프로젝트의 목표는 Android NewPipe를 그대로 포팅하는 것이 아니라, 스위치에서 실제로 안정적으로 동작하는 네이티브 MVP를 먼저 만드는 것이다.

[English README](./README.md)

## 현재 상태

Switch-NewPipe는 단순한 UI 스캐폴드 단계를 넘겼다. 현재 Borealis 기반 스위치 UI, 실제 YouTube 데이터 조회, 실기 재생, 로그 저장, 설정 persistence, 쿠키 import 기반 로그인 흐름까지 연결되어 있다.

현재 구현된 것:

- `홈`, `검색`, `구독`, `라이브러리`, `설정` 탭을 가진 Borealis 네이티브 UI
- `YouTubeCatalogService` 기반 실제 YouTube 홈 / 검색 피드
- 로그인 세션이 있을 때 `FEwhat_to_watch` 기반 개인화 홈 추천 우선 시도
- 쿠키 import 기반 로그인 세션 저장
- 인증된 `FEsubscriptions` browse 요청 기반 구독 피드
- 설명 / 채널 / 연관 영상 / 재생목록 / 댓글로 들어갈 수 있는 상세 화면
- `watch-next` 기반 연관 영상 파서
- `youtubei/v1/browse` 기반 재생목록 파서
- watch 페이지 continuation + `youtubei/v1/next` 기반 댓글 1페이지 파서
- 최근 시청 / 즐겨찾기 저장
- 시작 탭, 기본 홈 카테고리, 재생 정책, 짧은 영상 필터, 언어 저장
- 비동기 썸네일 로딩
- SDL2 + OpenGL ES + mpv 기반 스위치 전용 재생 루프
- 로딩 스피너와 상태 문구
- 제목 / 상태 / 화질 / 진행 바 / 볼륨을 보여주는 플레이어 OSD
- `sdmc:/switch/switch_newpipe.log` 로그 저장
- `make host` 기반 호스트 검증 경로
- 영어 / 한국어 i18n 및 앱 내 언어 설정

아직 없거나 미완성인 것:

- 다운로드
- WebView 로그인
- browse 기반 채널 홈 / 탭 구조
- 댓글 / 재생목록 전체 pagination

## 기능

### 홈 / 검색

- placeholder fixture가 아니라 실제 YouTube 데이터 사용
- 사이드바에서 추천, 구독 추천, 라이브, 음악, 게임을 선택하고 상단에서 계정을 확인한다.
- 실제 YouTube 응답 기반 검색
- 목록 화면에서 `A`로 즉시 재생
- `Y`로 상세 화면 진입

### 빠른 메뉴와 재생 설정

- 영상 카드에서 `ZR`을 누르면 다음 재생 지정, 대기열 추가, 즐겨찾기와 채널 이동을 선택할 수 있다.
- 메인 화면의 `ZL`은 재생 대기열을 연다. 순서 변경과 삭제가 가능하며 앱을 종료하면 비워진다.
- 재생 중 `ZR`은 챕터를 연다. 방향키로 선택하고 A로 이동하거나 B로 닫는다.
- 설정에서 목록 자동재생을 꺼도 직접 추가한 대기열은 순서대로 재생한다. 음량 조절은 음량 정보가 있는 큰 소리의 영상만 낮춘다.
- SponsorBlock은 기본으로 꺼져 있다. 켜면 영상 ID 해시 앞 네 자리를 [SponsorBlock](https://sponsor.ajay.app/)에 보내 협찬 구간을 조회한다. 탐색 가능한 범위에서만 자동으로 건너뛴다.
- 설정의 앱 업데이트 확인에서 정식판과 베타 포함 중 선택한다. 설치를 확인한 뒤 완료 안내가 나오면 앱을 재시작한다. 설치 경로는 `sdmc:/switch/` 아래의 `switch_newpipe.nro`이며 기존 파일은 `.bak`으로 보관한다. HTTPS와 GitHub 배포 파일 해시, SHA256SUMS.txt를 확인한다. 별도 배포 서명은 없다.

### 로그인 / 구독

구독 탭에서 L은 Google QR 로그인, R은 기존 쿠키 관리다. TV 로그인 시 상단에 YouTube 채널 이름과 프로필 사진이 표시된다. 추천은 구독 채널을 관련도순으로 번갈아 보여 주며 구독 추천은 최신순으로 정렬한다. 라이브는 이 중 방송 중인 영상만 표시한다. 음악과 게임은 공개 검색 결과를 사용한다.

세 탭에서 구독 채널 6개의 최근 업로드를 채널당 최대 6개씩 확인하고 결과를 2분간 공유한다. X로 다음 채널 묶음을 확인한다. 일부 방송은 누락될 수 있다. 이 추천은 기기에서 구성하며 TV 로그인 없이 쿠키만 있을 때는 YouTube 홈 피드를 먼저 시도한다.

인증 서버 주소가 포함된 빌드는 설정 파일 없이 3번부터 진행한다. 기기 인증과 토큰 갱신 요청은 화면에 표시된 서버를 거치며 채널 목록은 기기에서 YouTube로 직접 요청한다. [배포 설정](oauth-server/README.md)을 참고한다.

1. 독립 빌드나 개인 설정을 쓰려면 Google Cloud에서 YouTube Data API v3를 활성화하고 동의 화면을 설정한다. 테스트 상태라면 사용할 계정을 테스트 사용자에 추가한다.
2. [TV 및 제한된 입력 기기용 OAuth 클라이언트](https://developers.google.com/identity/protocols/oauth2/limited-input-device)를 만들고 다운로드한 JSON을 `sdmc:/switch/switch_newpipe_google.json`에 저장한다. 루트 또는 `installed` 아래에 `client_id`와 `client_secret`이 필요하다.
3. 구독 탭에서 L을 누르고 휴대폰으로 QR을 스캔한 뒤 화면의 코드를 입력해 읽기 권한을 승인한다. 대기 중 L을 다시 누르거나 다른 탭으로 이동하면 취소한다.
4. A로 채널 영상을 열고 X로 첫 페이지를 다시 불러온다. 채널 사진이 로드되기 전이나 실패한 경우에는 첫 글자를 표시한다.
5. 상단 계정 버튼이나 구독 탭의 L로 계정 목록을 연다. QR로 계정 추가를 선택하거나 저장한 채널 이름을 선택해 전환한다. 게스트(쿠키 로그인 시 YouTube)를 선택하면 TV 계정을 지우지 않고 비활성화한다. 현재 계정 삭제는 선택한 TV 계정만 지운다.

기기에 YouTube 채널 ID와 이름도 저장한다. 시청 기록과 즐겨찾기, 설정은 계정 간에 공유한다.

`sdmc:/switch/switch_newpipe_google_session.json`에는 독립 모드에서 평문 갱신 토큰이, 서버 모드에서는 재사용할 수 있는 암호화된 값이 저장된다. 설정과 세션 파일을 공유하지 않는다. 권한 자체를 취소하려면 Google 계정의 연결된 앱에서 삭제한다.

- 기본 인증 import 파일:
  - `sdmc:/switch/switch_newpipe_auth.txt`
- 지원 형식:
  - raw `Cookie` header
  - JSON `{"cookie_header":"..."}`
  - Netscape `cookies.txt`
- 정규화된 저장 세션:
  - `sdmc:/switch/switch_newpipe_session.json`
- `구독` 탭에서 `RB`로 세션 관리
- `X`로 구독 피드 새로고침
- 쿠키만 있으면 홈 `추천`은 개인화 피드를 먼저 시도

### 라이브러리

- 저장 파일:
  - `sdmc:/switch/switch_newpipe_library.json`
- 현재 지원:
  - 최근 시청
  - 즐겨찾기
  - 라이브러리 탭 내 섹션 전환
  - 현재 섹션 비우기

### 설정

- 저장 파일:
  - `sdmc:/switch/switch_newpipe_settings.json`
- 현재 지원:
  - 시작 탭
  - 기본 홈 카테고리
  - 재생 품질 정책
  - 짧은 영상 숨기기
  - 앱 언어
- 지원 언어:
  - 시스템 기본값
  - 한국어
  - 영어
- 설정 탭에서 `X`로 기본값 복원 가능

### 재생

플레이어 입력:

- `A`: 일시정지 / 재개
- `B`: 종료 확인 또는 다음 영상 자동재생 취소
- `위 / 아래`: 볼륨
- `좌 / 우`: 짧게 눌러 10초 이동, 길게 눌러 미리 본 뒤 놓으면 이동
- `LB / RB`: 60초 이동
- `X`: 화질, 배속, 자막 설정
- `Y`: 재생 정보 고정 또는 해제

재생 정책:

- `Best`
  - 독 모드면 1080p, 휴대 모드면 720p 자동 선택
- `1080p`
  - 항상 1080p(HLS) 목표, 필요 시 fallback
- `720p`
  - 항상 720p(HLS) 목표, 필요 시 fallback
- `320p`
  - 약 360p progressive 포맷으로 데이터 절약

현재 제한:

- progressive / UMP 경로의 시간 이동은 이미 받아둔 구간 안에서만 된다. 이동 가능한
  범위는 OSD 진행 바의 밝은 회색 구간으로 표시된다
- 라이브는 시간 이동이 안 된다

## 로그 / 저장 파일

- 로그:
  - `sdmc:/switch/switch_newpipe.log`
- 설정:
  - `sdmc:/switch/switch_newpipe_settings.json`
- 라이브러리:
  - `sdmc:/switch/switch_newpipe_library.json`
- 인증 import 파일:
  - `sdmc:/switch/switch_newpipe_auth.txt`
- 저장된 로그인 세션:
  - `sdmc:/switch/switch_newpipe_session.json`

## 레퍼런스

- `reference/NewPipe`
  - Android NewPipe 원본 레퍼런스
- `reference/` 아래의 무시된 Switch 재생 레퍼런스 앱
  - Borealis + mpv + ffmpeg 재생 구조 참고용
- `reference/wiliwili`
  - Switch / 멀티플랫폼 UI 및 재생 구조 레퍼런스

무시된 `reference/` 트리는 탐색/참고용이다.  
실제 빌드 의존성은 `vendor/borealis`, `vendor/lunasvg`, `vendor/third_party`, `vendor/switch-portlibs`에 직접 vendoring 되어 있다.

## 빌드

Switch 빌드:

```bash
./build.sh
```

호스트 검증:

```bash
make host
./build/host/switch_newpipe_host
./build/host/switch_newpipe_host --search Zelda
./build/host/switch_newpipe_host --subscriptions --auth-file ./switch_newpipe_auth.txt
./build/host/switch_newpipe_host --related 'https://www.youtube.com/watch?v=dQw4w9WgXcQ'
./build/host/switch_newpipe_host --channel 'https://www.youtube.com/watch?v=dQw4w9WgXcQ'
./build/host/switch_newpipe_host --playlist 'https://www.youtube.com/watch?v=ZZcuSBouhVA&list=PL8F6B0753B2CCA128'
./build/host/switch_newpipe_host --comments 'https://www.youtube.com/watch?v=dQw4w9WgXcQ'
./build/host/switch_newpipe_host --resolve 'https://www.youtube.com/watch?v=dQw4w9WgXcQ'
```

## 문서

- 구조:
  - `docs/architecture.md`
- 재생 메모:
  - `docs/playback.md`
- 툴체인 / 빌드:
  - `docs/toolchain.md`
- 현재 handoff:
  - `docs/handoff.md`
- 실기 테스트 체크리스트:
  - `docs/testing.md`
- 로드맵:
  - `docs/roadmap.md`
