# Switch-NewPipe Google OAuth 심사 자료

[인증 센터](https://console.cloud.google.com/auth/verification?project=switch-newpipe-519312) · [데이터 액세스](https://console.cloud.google.com/auth/scopes?project=switch-newpipe-519312) · [홈페이지](https://switchnewpipe.mir.sh/) · [개인정보처리방침](https://switchnewpipe.mir.sh/privacy)

## 범위 사용 근거

`https://www.googleapis.com/auth/youtube.readonly` 항목에 아래 문단을 입력한다.

Switch-NewPipe is an open-source Nintendo Switch homebrew client. Users can browse without signing in. When a user chooses Google sign-in in the Subscriptions tab, the app uses the OAuth device flow and requests youtube.readonly to display that user's subscribed channels. The Switch calls subscriptions.list with mine=true for channel titles, IDs, thumbnails and pagination, and channels.list with mine=true for the user's YouTube display name and channel picture. It uses channels.list, playlistItems.list and videos.list to show recent uploads and live streams from these subscriptions. Recommendations interleave those uploads in subscription relevance order. Selecting a channel opens its public video feed. An API key or basic profile scopes cannot retrieve the authenticated user's private subscriptions. youtube.readonly is the least privileged scope supported for this call. The app does not create, modify or delete subscriptions. The sign-in server handles token exchange and refresh. The Switch retrieves the channel list directly from Google.

## 추가 정보

Open Subscriptions and press L (Google QR). On a second device, open the Google verification page shown on the Switch, enter the code and authorize an account with YouTube subscriptions. After approval the Switch displays the channel names. Press A to open a channel's videos. Press B to return, then L and Remove current account to remove the local Google session. Users can revoke the grant in their Google Account. The public build uses https://switchnewpipe-auth.mir.sh for device authorization, polling and refresh. The server does not maintain a user database. The Switch stores a YouTube channel name, ID and encrypted refresh handle locally for each saved TV account. Cookie import is a separate optional feature and is not required for Google sign-in.

## 데모 촬영 순서와 영문 내레이션

공개 서버에 연결된 빌드와 구독 채널이 있는 테스트 계정을 사용한다. 기존 승인이 없는 계정으로 시작해 동의 화면 전체가 나오도록 한다. Switch와 브라우저를 함께 녹화한다. 비밀번호, 클라이언트 보안 비밀, 토큰, 개인 알림은 노출하지 않는다. 코드 사용이 끝난 후 영상을 공유한다.

1. 홈페이지와 개인정보처리방침을 열고 앱에서 로그인 전 홈을 보여 준다.
   “I can browse without signing in. I want to see the channels I subscribe to.”
2. Subscriptions에서 L을 눌러 Google QR과 토큰 처리 안내를 보여 준다.
   “I press L to start Google device authorization. The server handles sign-in and the Switch gets my channel list directly from YouTube.”
3. 두 번째 기기에서 Google 기기 인증 페이지를 열고 코드를 입력한다. 브라우저 주소 표시줄을 포함하고 동의 화면 언어를 English로 설정한다. 미인증 경고가 뜨면 녹화에 포함한다. 앱 이름, 계정 선택, 요청 권한 전체와 승인 과정을 보여 준다.
   “I choose my test account and review the permission to view my YouTube account.”
4. Switch에 구독 채널 목록이 표시되는 것을 확인한다. A로 구독 채널 하나를 열어 영상 목록을 보여 준다.
   “The app uses read-only access to list my subscriptions. Selecting a channel opens its public videos.”
5. B로 돌아가 L을 누르고 Remove current account를 선택한다.
   “This removes the session from this device. I can also revoke access in my Google Account.”

## 제출 전 점검

- 프로젝트의 모든 OAuth 클라이언트를 영상에 포함한다. Google은 동의 화면 주소창에서 클라이언트 ID를 확인할 수 있도록 요청한다. 기기 인증 흐름에서 ID가 보이지 않으면 URL을 조작하지 말고 실제 흐름을 유지한 채 공개 클라이언트 ID를 별도로 보여 주고 추가 정보에 차이를 설명한다. 이 경우 Google이 보완을 요청할 수 있다.
- 구독 목록이 실제로 뜨는지 확인한다. 로그의 `google: session saved`는 세션 저장만 의미한다. 목록 로딩 성공 시 `google: channel page loaded`가 기록된다.
- YouTube Studio에서 일부 공개(Unlisted)로 업로드하고 로그아웃한 브라우저에서 재생을 확인한다. 데이터 액세스에 영상 링크와 근거를 저장한 후 인증 센터에서 추가 정보와 최종 확인 항목을 검토한다.

[Google 민감한 범위 심사 가이드](https://developers.google.com/identity/protocols/oauth2/production-readiness/sensitive-scope-verification) · [동영상 요건](https://support.google.com/cloud/answer/13464321?hl=en)
