// usage: node dev/farm_preview.js <outDir> [fseed=5]
// Renders the farmstead preview mode of city_lab.html (?farm=old|new, towers/ruralkit.js farmModel / farmModelV2) and
// writes two review sheets:
//   r21_farm_preview_45m.png  old vs new farmstead side by side, game RTS camera (45 m, pitch 50 deg, fov 43 deg)
//   r21_farm_closeups.png     new barn / farmhouse (two colourways) / shed close up, plus the old models for reference
// No http server needed (route interception from disk, like dev/shots.js).
const fs = require('fs'), path = require('path');
const PW = require('./lib/pw.js');
(async () => {
  const out = path.resolve(process.argv[2] || '.'), fseed = +(process.argv[3] || 5);
  fs.mkdirSync(out, { recursive: true });
  const b = await PW.launch();
  const shot = async (q, w, h) => {
    const ctx = await b.newContext({ viewport: { width: w, height: h } });
    await PW.serve(ctx);
    const p = await ctx.newPage(), errs = [];
    p.on('pageerror', e => errs.push('PAGEERROR ' + e.message)); p.on('console', m => { if (m.type() === 'error') errs.push(m.text().slice(0, 300)); });
    await PW.freezeClock(p);
    await p.goto(PW.HOST + '/city_lab.html?' + q);
    await p.waitForFunction(() => window.__previewReady, null, { timeout: 120000 });
    await p.waitForTimeout(1500);
    const buf = await p.screenshot({ type: 'png' });
    console.log(q, '->', await p.title()); if (errs.length) console.log(errs.join('\n'));
    await ctx.close();
    return 'data:image/png;base64,' + buf.toString('base64');
  };
  // a labelled grid of images (cols per row), rendered by the browser
  const sheet = async (file, cells, cols, cw, ch, title) => {
    const ctx = await b.newContext({ viewport: { width: cols * cw, height: 40 + Math.ceil(cells.length / cols) * (ch + 28) } });
    const p = await ctx.newPage();
    await p.setContent(`<html><body style="margin:0;background:#20242a;font:16px sans-serif;color:#eee">
      <div style="height:40px;line-height:40px;padding-left:12px;font-weight:bold">${title}</div>
      <div style="display:grid;grid-template-columns:repeat(${cols},${cw}px)">${cells.map(c => `<div><div style="height:28px;line-height:28px;padding-left:10px">${c[0]}</div><img src="${c[1]}" style="width:${cw}px;height:${ch}px;display:block"></div>`).join('')}</div></body></html>`);
    await p.waitForTimeout(300);
    await p.screenshot({ path: path.join(out, file), type: 'png' });
    await ctx.close();
    console.log('wrote', path.join(out, file));
  };
  const cam45 = `fseed=${fseed}&dist=45&pitch=0.87&yaw=-0.6&fov=43&tz=3`;
  const W = 1200, H = 675;
  const old45 = await shot('farm=old&' + cam45, W, H), new45 = await shot('farm=new&' + cam45, W, H);
  await sheet('r21_farm_preview_45m.png', [['OLD (current bake): box barn, box house, open shed + silos', old45], ['NEW (farmModelV2, preview only): gambrel barn, porch farmhouse, timber shed + the same silos', new45]], 2, W, H,
    'Farmstead at the game RTS camera: 45 m, pitch 50 deg, vertical fov 43 deg (farm seed ' + fseed + ')');
  const cw = 800, chh = 560, close = [];
  close.push(['NEW barn: gambrel roof, cupolas, white trim, X-braced sliding doors, hay door + hood', await shot(`farm=new&only=barn&fseed=${fseed}&dist=30&yaw=-1.0&pitch=0.5&ty=4`, cw, chh)]);
  close.push(['NEW barn: long side + back gable (loft window, second door pair)', await shot(`farm=new&only=barn&fseed=${fseed}&dist=30&yaw=2.3&pitch=0.45&ty=4`, cw, chh)]);
  close.push(['NEW farmhouse: porch (posts, rails, steps), framed windows, chimney, gable roof', await shot(`farm=new&only=house&fseed=1&dist=22&yaw=-0.4&pitch=0.45&ty=3`, cw, chh)]);
  close.push(['NEW farmhouse, another colourway (white, shutters)', await shot(`farm=new&only=house&fseed=0&dist=22&yaw=0.5&pitch=0.45&ty=3`, cw, chh)]);
  close.push(['NEW timber shed: plank walls, metal gable roof, two open bays + Z-braced doors', await shot(`farm=new&only=shed&fseed=${fseed}&dist=18&yaw=-0.7&pitch=0.42&ty=2`, cw, chh)]);
  close.push(['OLD barn / house / shed (same camera as the 45 m view, closer)', await shot(`farm=old&fseed=${fseed}&dist=32&yaw=-0.6&pitch=0.6&tz=0`, cw, chh)]);
  await sheet('r21_farm_closeups.png', close, 2, cw, chh, 'r21 farm buildings v2 (25 cm building voxel, building palette): close-ups');
  await b.close();
})();
