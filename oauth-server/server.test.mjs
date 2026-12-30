import { test } from 'node:test';
import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { once } from 'node:events';
import { service } from './server.mjs';
import { site } from './pages.mjs';

test('Device login, consent, refresh and request boundaries', async t => {
  const config = {client_id:'sample',client_secret:'test-only'};
  const replies = [
    {device_code:'device',verification_url:'https://www.google.com/device',user_code:'CODE',expires_in:300,interval:5},
    {error:'authorization_pending'},
    {error:'slow_down'},
    {access_token:'first', refresh_token:'refresh', extra:'hidden'},
    {access_token:'next'},
    {error:'unexpected', error_description:'private'},
  ];
  const sent = [];
  const app = service({installed:config}, randomBytes(32), async (url, {body}) => {
    sent.push([url,Object.fromEntries(body)]);
    return Response.json(replies.shift());
  });
  app.listen(0, '127.0.0.1');
  await once(app,'listening');
  t.after(() => app.close());
  const website = site().listen(0,'127.0.0.1');
  await once(website,'listening');
  t.after(() => website.close());
  const origin = 'http://127.0.0.1:' + website.address().port;
  assert.equal((await fetch(origin+'/device',{method:'POST'})).status,404);
  for (const path of ['/', '/privacy', '/icon.jpg']) {
    const r = await fetch(origin + path);
    assert.equal(r.status, 200);
    if (path === '/icon.jpg') assert.equal(r.headers.get('content-type'), 'image/jpeg');
    else {
      const text = await r.text();
      assert.match(text, /Switch-NewPipe/);
      assert.match(text, /href="\/privacy"/);
      assert.ok(!text.includes(config.client_secret));
    }
  }
  assert.equal((await fetch(origin+'/server.mjs')).status,404);
  assert.equal(sent.length,0);
  const post = async (path, fields) => {
    const r = await fetch('http://127.0.0.1:' + app.address().port + path,
      {method:'POST',body:new URLSearchParams(fields)});
    assert.equal(r.headers.get('cache-control'), 'no-store');
    return r.json();
  };
  assert.deepEqual(await post('/device',{start:1,scope:'other'}), {});
  const {device_code,user_code} = await post('/device',{start:1});
  assert.equal(user_code,'CODE');
  assert.notEqual(device_code,'device');
  assert.deepEqual(sent[0],['https://oauth2.googleapis.com/device/code',
    {client_id:'sample',scope:'https://www.googleapis.com/auth/youtube.readonly'}]);
  assert.deepEqual(await post('/refresh',{refresh_token:device_code}),{error:'invalid_grant'});
  assert.deepEqual(await post('/poll',{device_code:'bogus'}),{error:'expired_token'});
  assert.equal(sent.length,1);
  for (const error of ['authorization_pending','slow_down'])
    assert.deepEqual(await post('/poll',{device_code}),{error});
  const session = await post('/poll',{device_code});
  assert.equal(sent[1][1].device_code,'device');
  assert.equal(session.access_token,'first');
  assert.equal(session.extra,undefined);
  assert.notEqual(session.refresh_token,'refresh');
  assert.deepEqual(await post('/refresh',{refresh_token:session.refresh_token}),{access_token:'next'});
  assert.equal(sent.at(-1)[1].refresh_token,'refresh');
  assert.deepEqual(await post('/device',{start:1}),{error:'unavailable'});
});
