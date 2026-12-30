# Architecture

## 목표 범위

- 스위치 홈브류에서 실제로 돌아가는 YouTube MVP 유지
- Android NewPipe 전체 복제보다, 실기 안정성과 입력 흐름 단순화를 우선
- 공용 로직은 호스트에서 빠르게 검증하고, 최종 기준은 항상 Switch 실기

## 현재 레이어

### 1. Switch UI

위치: `src/`, `include/`, `resources/`

- Borealis 기반 앱 프레임
- 좌측 사이드바 + 탭 구조
- `Home`, `Search`, `Subscriptions`, `Library`
- 카드 그리드와 상세 다이얼로그
- 목록 입력
  - `A`: 바로 재생
  - `Y`: 상세

### 2. 공용 데이터 계층

위치: `src/common/`, `include/newpipe/`

- `CatalogService`
- `FixtureCatalogService`
- `YouTubeCatalogService`
- `AuthStore`
- `LibraryStore`
- `StreamItem`, `StreamDetail`, `HomeFeed`, `SearchResults`

현재 기본 경로는 `YouTubeCatalogService`다.

- 홈은 `추천 / 라이브 / 음악 / 게임` 프리셋 검색으로 구성된다
- 검색과 홈 카드 모두 실제 YouTube 응답에서 파싱한다
- 구독 탭은 저장된 로그인 세션이 있으면 `FEsubscriptions` browse feed를 사용한다
- 상세는 `youtubei/v1/player`로 설명/채널 ID를 보강한다
- 채널 목록은 YouTube RSS feed를 사용한다
- 연관 추천은 현재 제목+채널 기반 검색 fallback이다

### 3. 네트워크 / 해석 계층

위치: `src/common/http_client.cpp`, `src/common/auth_store.cpp`, `src/common/youtube_resolver.cpp`

- `HttpClient`
- `AuthStore`
- `YouTubeResolver`
- `LibraryStore`

현재 인증 흐름:

1. 외부에서 가져온 쿠키를 `switch_newpipe_auth.txt`로 import
2. `switch_newpipe_session.json`에 정규화 저장
3. `SAPISID` 또는 `__Secure-3PAPISID`로 `SAPISIDHASH` 생성
4. 인증된 `youtubei/v1/browse` 호출에 `Cookie` + `Authorization` 헤더 부착

현재 재생 URL 해석 흐름:

1. Android `youtubei/v1/player`로 기본 playable format 조회
2. 720p adaptive가 있으면 iOS player API로 HLS manifest 확보 시도
3. 720p HLS direct 재생 우선
4. 실패 시 progressive 스트림 fallback 메타 유지

### 4. 썸네일 / 로그 / 런타임 보조

위치: `src/common/image_loader.cpp`, `src/common/log.cpp`, `src/common/runtime.cpp`

- Switch의 비동기 이미지 로더는 썸네일과 구독 채널 사진 전용 HTTPS 연결을 재사용한다. 빈 큐에서는 작업이 들어올 때까지 대기한다.
- 이미지 응답은 한 장당 2 MiB로 제한한다. 메모리 캐시는 압축 데이터 8 MiB 또는 256개 중 먼저 도달한 한도에서 오래된 항목부터 비운다. 렌더링된 텍스처는 이 한도에 포함되지 않는다.
- 플레이어 전환 시 로더는 진행 중인 전송에 취소를 요청하고, 남은 대기열은 내려받지 않고 해제한다.
- `sdmc:/switch/switch_newpipe.log` 파일 로그
- UI -> 플레이어 재생 요청 큐
- 재생 실패 메시지 전달

### 5. Switch 전용 재생 계층

위치: `src/switch/switch_player.cpp`

- SDL2 윈도우
- OpenGL ES 기반 `libmpv` 렌더링
- 로딩 화면과 상태 문구
- 입력 처리
  - `A`: pause / resume
  - `B`: exit
  - `위 / 아래`: volume
- progressive 스트림용 캐시 브리지

현재 seek는 꺼져 있다.

### 6. 공용 호스트 검증

위치: `src/host/`, `Makefile`

- `make host`
- 검색 결과 확인
- resolver 출력 확인

## 현재 실행 흐름

```text
main()
  -> Borealis init
  -> MainActivity push
  -> Home/Search UI render
  -> 카드에서 재생 요청 큐 등록
  -> Borealis 종료
  -> SwitchPlayer 실행
  -> YouTubeResolver로 URL 해석
  -> mpv 재생
  -> B 종료 시 UI 재시작
```

## 현재 데이터 흐름

```text
Home/Search tab
  -> YouTubeCatalogService
  -> youtubei/v1/search
  -> StreamItem 목록
  -> StreamCard + ImageLoader

Subscriptions tab
  -> AuthStore
  -> YouTubeCatalogService
  -> youtubei/v1/browse (FEsubscriptions)
  -> StreamItem 목록
  -> StreamCard + ImageLoader
```

## 현재 재생 흐름

```text
PlaybackRequest
  -> YouTubeResolver
  -> 720p HLS direct 또는 progressive URL
  -> SwitchPlayer
  -> 필요 시 switchcache 브리지
  -> mpv render loop

PlaybackRequest enqueue
  -> LibraryStore history update
  -> Borealis 종료
  -> SwitchPlayer
```

## 구독 채널용 Google 로그인

`src/tab/google_login.cpp`는 Borealis 작업 스레드에서 `src/switch/google_device.cpp`의 기기 인증과 YouTube Data API 요청을 실행한다. 화면에는 Google 인증 URL과 사용자 코드만 표시한다. QR은 Nayuki QR Code generator C 구현(MIT, 9a217d443937f60cc56c1458c39a211d7f2d3af5)으로 기기에서 생성한다.

Google 세션은 AuthStore 쿠키와 분리한다. 구독 채널은 subscriptions.list로 50개씩 조회하고 채널 선택 시 기존 RSS 경로를 이용한다. OAuth 토큰을 홈이나 재생 요청에 보내지 않는다.

개인 JSON이 없고 빌드에 `NEWPIPE_OAUTH_ORIGIN`이 설정된 경우 기기 인증, 승인 확인, 토큰 갱신을 [인증 서버](../oauth-server/README.md)로 보낸다. 서버는 Google의 기기 코드와 갱신 토큰을 암호화해 앱에 전달한다. 앱은 서버 주소별로 세션을 구분하고 QR 화면에서 사용자에게 서버 주소를 알린다. 서버에 채널 조회 요청은 보내지 않는다.

## 아직 비어 있는 부분

- 채널 / 관련 영상 / 재생목록 계층
- 영구 저장소
- 플레이어 OSD / 화질 선택 / seek
- 개인화 추천 홈
- WebView 로그인
- 댓글 / 재생목록 / 다운로드
