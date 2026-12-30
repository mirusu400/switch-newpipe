import { createServer } from 'node:http';
import { randomBytes, createCipheriv, createDecipheriv } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';

const scope = 'https://www.googleapis.com/auth/youtube.readonly';
const grant = 'urn:ietf:params:oauth:grant-type:device_code';
const allowed = new Set(['authorization_pending','slow_down','access_denied','expired_token','invalid_grant']);
const string = value => typeof value === 'string' && value.length > 0;

export function service(config, key, send = fetch) {
  const {client_id, client_secret} = config.installed ?? config;
  if (!string(client_id) || !string(client_secret) || key.length !== 32)
    throw new Error('Missing OAuth service credentials');

  // Only codes issued by this service for its fixed scope may be exchanged.
  // Keep no server-side sessions. Bind opaque handles to client and grant type.
  function seal(kind, value, expires = 0) {
    if (!string(value)) throw new Error('Missing token');
    const iv = randomBytes(12);
    const cipher = createCipheriv('aes-256-gcm', key, iv);
    cipher.setAAD(Buffer.from(kind + ':' + client_id));
    const body = cipher.update(JSON.stringify({value, expires}));
    return Buffer.concat([iv, body, cipher.final(), cipher.getAuthTag()]).toString('base64url');
  }

  function open(kind, handle) {
    if (!string(handle) || !/^[\w-]+$/.test(handle)) return null;
    try {
      const raw = Buffer.from(handle, 'base64url');
      const cipher = createDecipheriv('aes-256-gcm', key, raw.subarray(0, 12));
      cipher.setAAD(Buffer.from(kind + ':' + client_id));
      cipher.setAuthTag(raw.subarray(-16));
      const data = Buffer.concat([cipher.update(raw.subarray(12, -16)), cipher.final()]);
      const {value, expires} = JSON.parse(data.toString());
      return expires && Date.now() >= expires ? null : value;
    } catch { return null; }
  }

  async function google(path, form) {
    const response = await send('https://oauth2.googleapis.com/' + path, {
      method: 'POST', redirect: 'error', signal: AbortSignal.timeout(10000),
      body: new URLSearchParams({client_id, ...form}),
    });
    const data = await response.json();
    if (!response.ok || data.error)
      return {error: allowed.has(data.error) ? data.error : 'unavailable'};
    return data;
  }

  return createServer({requestTimeout: 15000, headersTimeout: 10000}, async (req, res) => {
    const reply = (status, obj) => {
      res.writeHead(status, {'Content-Type':'application/json','Cache-Control':'no-store'});
      res.end(JSON.stringify(obj));
    };
    try {
      if (req.method === 'GET' && req.url === '/health') return reply(200, {ok:true});
      const field = new Map([['/device','start'],['/poll','device_code'],['/refresh','refresh_token']]).get(req.url);
      if (req.method !== 'POST' || !field) return reply(404, {});
      if (req.headers.origin || req.headers['content-type']?.split(';')[0] !== 'application/x-www-form-urlencoded')
        return reply(400, {});
      const chunks = [];
      let count = 0;
      for await (const chunk of req) {
        if ((count += chunk.length) > 8192) return reply(413, {});
        chunks.push(chunk);
      }
      const form = new URLSearchParams(Buffer.concat(chunks).toString());
      if (form.size !== 1 || !form.has(field)) return reply(400, {});
      if (field === 'start') {
        if (form.get(field) !== '1') return reply(400, {});
        const d = await google('device/code', {scope});
        if (d.error) return reply(503, {error:'unavailable'});
        const {verification_url, user_code, interval, expires_in} = d;
        if (!string(user_code) || !verification_url.startsWith('https://') ||
            !Number.isSafeInteger(expires_in) || expires_in <= 0) throw new Error();
        return reply(200, {verification_url, user_code, interval, expires_in,
          device_code: seal('device_code', d.device_code, Date.now() + expires_in * 1000)});
      }
      const poll = field === 'device_code';
      const value = open(field, form.get(field));
      if (!value) return reply(400, {error:poll ? 'expired_token' : 'invalid_grant'});
      const data = await google('token', {client_secret, [field]:value, grant_type:poll ? grant : field});
      if (data.error) return reply(400, {error:data.error});
      if (!string(data.access_token) || (data.scope && data.scope !== scope)) throw new Error();
      const result = {access_token:data.access_token};
      if (poll) result.refresh_token = seal('refresh_token', data.refresh_token);
      return reply(200, result);
    } catch { return reply(503, {error:'unavailable'}); }
  });
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const config = JSON.parse(readFileSync('/run/secrets/google.json', 'utf8'));
  service(config, readFileSync('/run/secrets/key')).listen(8080, '0.0.0.0');
}
