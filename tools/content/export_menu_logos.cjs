/** Rebuild the native menu artwork with @resvg/resvg-js 2.6.2.
 * The PNGs are committed so building the game does not require Node.
 */
const fs = require('node:fs');
const path = require('node:path');
const { Resvg } = require('@resvg/resvg-js');

const root = path.resolve(__dirname, '../../shared/assets/branding');
for (const [suffix, width] of [['', 1024], ['-wordmark', 2048], ['-horizontal', 2048], ['-stacked', 1536]]) {
  const base = path.join(root, 'rinkside' + suffix);
  const source = fs.readFileSync(base + '-red.svg', 'utf8');
  const svg = source.replaceAll('#E3203D', '#FFFFFF');
  const image = new Resvg(svg, { fitTo: { mode: 'width', value: width } }).render();
  const pixels = image.pixels;
  let opaque = 0;
  for (let i = 0; i < pixels.length; i += 4) {
    if (pixels[i + 3] !== 255) continue;
    if (pixels[i] !== 255 || pixels[i + 1] !== 255 || pixels[i + 2] !== 255)
      throw new Error('Unexpected color in ' + base);
    ++opaque;
  }
  if (!opaque || pixels[3] || pixels[pixels.length - 1]) throw new Error('Invalid artwork in ' + base);
  fs.writeFileSync(base + '-white.svg', svg);
  fs.writeFileSync(base + '-white.png', image.asPng());
}

for (const name of ['whistle', 'offside', 'icing']) {
  const base = path.join(root, 'broadcast-' + name);
  fs.writeFileSync(base + '.png', new Resvg(fs.readFileSync(base + '.svg')).render().asPng());
}
