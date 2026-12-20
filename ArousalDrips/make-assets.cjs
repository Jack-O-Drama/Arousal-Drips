const fs = require('node:fs');
const path = require('node:path');

const [input, output] = process.argv.slice(2);
if (!input || !output) throw new Error('Pass the extracted asset Data directory and the output Data directory.');

function copyAsset(relative, expectedPaths, adjust = data => data) {
    const data = fs.readFileSync(path.join(input, relative));
    let found = 0;
    for (const separator of ['/', '\\']) {
        const from = Buffer.from('Anatomy' + separator);
        const to = Buffer.from('SFXDrip' + separator);
        for (let offset = data.indexOf(from); offset >= 0; offset = data.indexOf(from, offset + from.length)) {
            to.copy(data, offset);
            ++found;
        }
    }
    if (found !== expectedPaths) {
        throw new Error(`Expected ${expectedPaths} Anatomy asset paths in ${relative}, found ${found}.`);
    }
    const destination = path.join(output, relative.replace('Anatomy', 'SFXDrip'));
    fs.mkdirSync(path.dirname(destination), {recursive: true});
    fs.writeFileSync(destination, adjust(data));
}

function enableAlphaCutout(data) {
    if (data.toString('ascii', 0, 4) !== 'BGSM' || data.readUInt32LE(4) !== 2 ||
        data[32] !== 0 || data[42] !== 0) {
        throw new Error('Expected the original opaque Anatomy strand material.');
    }
    // Keep the working depth and blend modes. The diffuse alpha mask cuts out
    // parts of the solid surface without submitting it as blended geometry.
    data[41] = 108;
    data[42] = 1;
    return data;
}

function addDiffuseMask(data) {
    if (data.toString('ascii', 0, 4) !== 'DDS ' || data.readUInt32LE(4) !== 124 ||
        data.readUInt32LE(12) !== 16 || data.readUInt32LE(16) !== 16 ||
        data.readUInt32LE(88) !== 32 || data.readUInt32LE(104) !== 0xff000000 ||
        data.length !== 128 + 16 * 16 * 4) {
        throw new Error('Expected the original 16x16 BGRA Anatomy diffuse texture.');
    }
    const bayer = [
        [0, 8, 2, 10],
        [12, 4, 14, 6],
        [3, 11, 1, 9],
        [15, 7, 13, 5]
    ];
    for (let y = 0; y < 16; ++y) {
        for (let x = 0; x < 16; ++x) {
            const pixel = 128 + (y * 16 + x) * 4;
            // A quarter of the pixels cut out and a greyer colour, so the strand reads as
            // fluid with highlights. Half cut out showed as a net on the thicker strand (0.3.0).
            for (let channel = 0; channel < 3; ++channel) {
                data[pixel + channel] = Math.round(data[pixel + channel] * 0.7);
            }
            data[pixel + 3] = bayer[y % 4][x % 4] < 12 ? 255 : 0;
        }
    }
    return data;
}

for (let i = 0; i < 16; ++i) {
    copyAsset(`Meshes/Anatomy/Strand/Strand${String(i).padStart(2, '0')}.nif`, 1);
}
copyAsset('Materials/Anatomy/Strand.bgsm', 2, enableAlphaCutout);
copyAsset('Textures/Anatomy/Strand/Strand_d.dds', 0, addDiffuseMask);
copyAsset('Textures/Anatomy/Strand/Strand_s.dds', 0);
