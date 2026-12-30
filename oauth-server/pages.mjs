import { readFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { pathToFileURL } from 'node:url';

const repo = 'https://github.com/mirusu400/switch-newpipe';
const contact = '<a href="https://github.com/mirusu400/switch-newpipe/issues">GitHub Issues</a>';
const policy = '<a href="/privacy">개인정보처리방침</a>';
const youtube = '<a href="https://www.youtube.com/t/terms">YouTube 서비스 약관</a>';
const icon = readFileSync(new URL('../resources/icon/icon.jpg', import.meta.url));

function page(title, body) {
  return `<!doctype html>
<html lang="ko"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>${title}</title><link rel="icon" href="/icon.jpg">
<style>
*{box-sizing:border-box}body{margin:0;background:#101116;color:#eeeef4;font:17px/1.8 system-ui,sans-serif;word-break:keep-all;overflow-wrap:anywhere}
header,main,footer{width:min(92%,760px);margin:auto}header,nav,footer,.brand{display:flex;align-items:center;flex-wrap:wrap;gap:18px}header,footer{justify-content:space-between;font-size:14px;color:#c3c5d2;padding:22px 0}
header{border-bottom:1px solid #353640}.brand{gap:10px;font-weight:700;font-size:16px}img{border-radius:10px}a{color:#85e4d4;text-underline-offset:4px}nav a,.brand{color:#f6f6fa;text-decoration:none}a:hover{text-decoration:underline}
main{padding:clamp(32px,7vw,82px) 0}h1,h2{letter-spacing:-.04em;line-height:1.2}h1{font-size:clamp(34px,7vw,64px);margin:10px 0 24px}h2{margin:44px 0 10px;font-size:24px}p{margin:0 0 16px;color:#c6c9d5}small{color:#86e7d8;font-weight:600;letter-spacing:.06em}.cta{display:inline-block;color:white;font-weight:700;padding:10px 20px;border-radius:10px;background:#c63339;margin:10px 20px 10px 0}
footer{border-top:1px solid #353640}code{font-size:.89em;color:#f3dbb7}li+li{margin-top:10px}
</style></head>
<body><header><a class="brand" href="/"><img src="/icon.jpg" width="40" height="40" alt="">Switch-NewPipe</a>
<nav>${policy}<a href="${repo}">GitHub</a></nav></header>
<main>${body}</main><footer><span>Switch-NewPipe · mirusu400</span>${policy}${contact}</footer></body></html>`;
}

const home = page('Switch-NewPipe | Nintendo Switch 홈브루용 YouTube 클라이언트', `
<small>NINTENDO SWITCH HOMEBREW</small>
<h1>Switch-NewPipe</h1>
<p>Nintendo Switch에서 YouTube 동영상을 검색하고 시청하는 오픈 소스 홈브루 앱입니다. 로그인 없이 영상을 재생하고, 최근 본 영상과 즐겨찾기를 기기에 저장할 수 있습니다.</p>
<a class="cta" href="${repo}/releases/latest">최신 버전 다운로드</a><a href="${repo}#install">설치 방법</a>
<h2>구독 채널을 보려면</h2>
<p>QR 로그인을 지원하는 버전에서 구독 탭을 열고 L 버튼을 누르세요. 휴대폰으로 QR을 스캔한 후 Google 페이지에 기기 화면의 코드를 입력합니다. 이 웹사이트에 코드나 비밀번호를 입력할 필요가 없습니다.</p>
<p>Google 계정 연결은 선택 사항입니다. 내 YouTube 채널 이름, 구독 채널과 최근 영상 및 라이브 정보를 표시하기 위해 YouTube 읽기 전용 권한을 요청합니다. 채널을 선택하면 해당 채널의 최근 영상을 볼 수 있습니다. 앱에서 구독을 변경하지 않습니다.</p>
<h2>이용 안내</h2>
<p>이 앱은 mirusu400이 개발한 독립 프로젝트이며 Nintendo, Google, YouTube 또는 NewPipe의 공식 앱이 아닙니다. YouTube 이용에는 ${youtube}이 적용됩니다. 로그인 전에 ${policy}에서 데이터 처리와 연결 해제 방법을 확인하세요.</p>
<p>오류 제보와 사용 문의는 ${contact}로 보내주세요. 공개 게시물에 로그인 코드, 쿠키, 세션 파일이나 원본 로그를 첨부하지 마세요.</p>`);

const privacy = page('개인정보처리방침 | Switch-NewPipe', `
<small>SWITCH-NEWPIPE · PRIVACY</small>
<h1>개인정보처리방침</h1>
<p>시행일 2026년 12월 30일</p>
<p>이 안내는 mirusu400이 운영하는 Switch-NewPipe 앱과 인증 서버에 적용됩니다. 앱은 YouTube API 서비스를 사용합니다. Google의 데이터 처리 방식은 <a href="https://policies.google.com/privacy">Google 개인정보처리방침</a>에서 확인할 수 있습니다.</p>
<h2>계정 연결과 구독 조회</h2>
<p>Google 로그인을 선택하면 앱은 <code>youtube.readonly</code> 권한으로 YouTube Data API에 내 YouTube 채널 이름과 프로필 사진, 구독 채널의 이름과 ID, 채널 사진, 최근 업로드 목록과 영상 정보(제목, 게시 시각, 길이, 라이브 여부)를 요청합니다. 기기는 이를 메모리에서 처리해 계정 이름과 채널 목록, 구독 기반 추천과 최신 영상, 라이브를 표시합니다. 구독 목록은 인증 서버로 보내지 않습니다.</p>
<p>앱은 Google 로그인에 필요한 인증 코드와 토큰을 처리합니다. 비밀번호는 Google 페이지에서 입력하며 앱이나 인증 서버에서 받지 않습니다. Google 사용자 데이터는 로그인 유지와 사용자가 요청한 기능에 사용하며 광고, 판매 또는 AI 모델 학습에 사용하지 않습니다.</p>
<h2>인증 서버와 네트워크</h2>
<p>공용 로그인에서는 기기 코드 발급, 승인 확인, 토큰 갱신 요청이 Cloudflare Tunnel을 통해 switchnewpipe-auth.mir.sh와 Google 사이를 오갑니다. Cloudflare는 HTTPS 연결을 처리하며 IP 주소, 요청 내용과 접속 시각 등의 정보를 처리할 수 있습니다. <a href="https://www.cloudflare.com/privacypolicy/">Cloudflare 개인정보처리방침</a>을 참고하세요.</p>
<p>인증 서버는 요청 중 기기 코드와 Google 토큰을 처리합니다. 별도의 사용자 세션 데이터베이스를 두지 않으며 앱 서버 코드가 요청 본문이나 토큰을 로그에 기록하지 않습니다. 갱신 토큰은 암호화한 뒤 기기에 돌려줍니다. 기기에 개인 OAuth 설정 파일을 설치한 경우에는 Google과 직접 통신하고 갱신 토큰을 기기에 평문으로 저장합니다.</p>
<p>검색어, 영상 및 채널 식별자와 재생 요청은 콘텐츠를 제공하는 YouTube 및 Google 서버에 전달됩니다. 별도로 쿠키 가져오기를 사용하면 앱이 쿠키를 기기에 저장하고 로그인된 YouTube 요청에 사용합니다. 가져온 쿠키는 QR 인증 서버에 전송하지 않습니다.</p>
<h2>저장 기간과 삭제 방법</h2>
<p>SD 카드의 <code>switch/</code> 폴더에 다음 파일이 남습니다. 인증 파일은 다른 사람이 재사용할 수 있으므로 공유하지 마세요.</p>
<ul>
<li>TV 계정별 채널 이름, ID와 로그인 정보는 <code>switch_newpipe_google_session.json</code>에 저장됩니다. 구독 탭에서 L을 누르고 현재 계정 삭제를 선택하면 그 계정 정보만 삭제됩니다. 게스트로 전환하면 저장된 계정은 유지됩니다. Google 계정에 부여한 권한은 <a href="https://security.google.com/settings/security/permissions">Google 계정 권한 설정</a>에서 Switch-NewPipe를 선택해 별도로 철회할 수 있습니다.</li>
<li>쿠키 로그인은 R의 세션 메뉴에서 로그아웃하거나 <code>switch_newpipe_session.json</code>을 삭제합니다. 직접 복사한 쿠키 원본과 개인 OAuth 설정 파일은 따로 삭제해야 합니다.</li>
<li>최근 본 영상, 즐겨찾기와 설정은 각각 <code>switch_newpipe_library.json</code>과 <code>switch_newpipe_settings.json</code>에 저장됩니다. 앱을 종료하고 파일을 삭제하면 해당 기록이나 설정이 초기화됩니다.</li>
<li>진단 로그 <code>switch_newpipe.log</code>에는 검색어, 영상 제목과 요청 URL이 포함될 수 있습니다. 앱 시작 시 덮어쓰며 직접 삭제할 수도 있습니다.</li>
</ul>
<p>기기에 저장된 정보는 로그아웃, 직접 삭제 또는 덮어쓰기 전까지 남을 수 있습니다. 데이터 처리나 삭제에 관한 문의는 Google 동의 화면의 지원 이메일을 이용하세요. ${contact}에는 공개 가능한 질문만 남겨주세요.</p>
<p><a href="/">Switch-NewPipe 홈으로 돌아가기</a></p>`);

const pages = new Map([['/',home],['/privacy',privacy],['/icon.jpg',icon]]);
export function servePage(req,res) {
  if (req.method !== 'GET' && req.method !== 'HEAD') return false;
  const body = pages.get(req.url.split('?')[0]);
  if (!body) return false;
  res.writeHead(200, {
    'Content-Type':Buffer.isBuffer(body) ? 'image/jpeg' : 'text/html; charset=utf-8',
    'Cache-Control':'no-cache',
    'X-Content-Type-Options':'nosniff',
    'Content-Security-Policy':"default-src 'none'; img-src 'self'; style-src 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'",
    'Referrer-Policy':'no-referrer',
  });
  res.end(req.method === 'HEAD' ? undefined : body);
  return true;
}

export function site() {
  return createServer((req, res) => {
    if (!servePage(req, res)) res.writeHead(404).end();
  });
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href)
  site().listen(8080, '0.0.0.0');
