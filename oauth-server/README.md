# Switch-NewPipe OAuth service

The release app can use a dedicated HTTPS service for the Google TV device
flow. An SD card client file overrides the service. A build with no origin
uses only the SD file. Google Cloud publishing and GitHub releases are separate.

## Server

Run Node 24 with Docker Compose. Copy server.mjs and compose.yaml to
a dedicated host directory.
Under secrets/ provision the TV client JSON
as google.json and a persistent 32-byte random key as key. For a new
installation run `umask 077; mkdir -p secrets; test -e secrets/key || openssl rand -out secrets/key 32`.
The container runs as UID 1000. Restrict the secrets directory to its owner
and the two files to mode 0600. Never put either in a GitHub variable, image,
build cache, workflow artifact or public directory.

Start with `docker compose up -d`. Check `curl -fsS http://127.0.0.1:18437/health`.
Keep this port private. Use an HTTPS reverse proxy with a trusted certificate
and automatic renewal. See nginx.conf.example for host networking, path
allowlisting and per-client rate limits. Avoid recording request or response
bodies in proxy, monitoring and application logs. Verify HTTPS before configuring CI.

When using Cloudflare Tunnel on the Docker host, route the dedicated public
hostname to `http://127.0.0.1:18437`. The public URL must use HTTPS. A tunnel
pointing directly to the service skips the example nginx limits. Apply rate
limits at the edge, especially for POST /device, and bypass caching for all
routes. Avoid browser-only challenges on these API paths. If cloudflared is
in another container, its localhost is not the host loopback.

The current release hostname is `https://switchnewpipe-auth.mir.sh`.
The separate public site at `https://switchnewpipe.mir.sh` serves / and /privacy.
Deploy pages.mjs, compose.site.yaml and resources/icon/icon.jpg in their own
directory. Run `NEWPIPE_ICON_FILE=./icon.jpg docker compose -f compose.site.yaml up -d`
and route only the website hostname to http://127.0.0.1:18438.
Check `/health` without credentials. To test the release path in Ryujinx,
use a clean virtual SD card or back up the local client and its matching
session together before starting the app. A local client file takes priority.

POST /device accepts start=1. POST /poll accepts device_code and POST /refresh
accepts refresh_token. All requests are form encoded. Only youtube.readonly
is requested. Google tokens transit the service. The server keeps no session
database and returns encrypted device and refresh handles bound to this client.
The Switch uses its access token to call YouTube directly. Treat handles as
sensitive. A new key invalidates existing handles and requires sign-in again.
Local sign-out deletes the stored handle. Users revoke grants in their Google Account.

## Release

1. Run `node --test oauth-server/server.test.mjs` and check the public /health endpoint.
2. In GitHub Settings → Secrets and variables → Actions → Variables, set
   `NEWPIPE_OAUTH_ORIGIN` to the public HTTPS origin without a path or trailing slash.
   This address is visible in every compiled release. Restrict variable editing
   to trusted maintainers. Never reuse an abandoned hostname.
3. Run Release Build manually on the updated branch before publishing a release.
   For a local build use `NEWPIPE_OAUTH_ORIGIN=https://auth.example.org ./build.sh`.
   Confirm the QR screen displays the intended service on a clean SD card and
   test login, channel list, session restore and sign-out.
4. Set the Google Auth Platform audience to External. Use test users for staging.
   Before general availability publish the app and complete applicable Google
   verification, privacy disclosures and YouTube API compliance review.

Rolling back to an empty origin requires another build. Removing a GitHub
variable does not change already distributed binaries.
