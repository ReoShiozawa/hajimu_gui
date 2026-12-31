// ネイティブ実スクリーンショット（P6）から両GPUの描画色を検証。
// 3Dは赤・緑、2Dは上部青・下部マゼンタ。最終奇数版の画面を使用する。
import {readFileSync} from "node:fs";
import assert from "node:assert/strict";
const image = readFileSync(process.argv[2]);
const m = /^P6\s+(\d+)\s+(\d+)\s+255\n/.exec(image.subarray(0,80).toString("latin1"));
assert(m, "PPM形式");
const w = Number(m[1]), h = Number(m[2]), start = m[0].length;
assert(image.length === start + w*h*3);
let red=0,green=0,blue=0,magenta=0;
for (let y=0;y<h;y++) for(let x=0;x<w;x++) {
    const i=start+3*(y*w+x), r=image[i],g=image[i+1],b=image[i+2];
    if(x<w*.49 && r>200&&g<60&&b<60)red++;
    if(x<w*.49 && g>200&&r<40&&b<40)green++;
    if(x>w*.49 && y<h*.48 && b>200&&g>90&&g<160&&r<40)blue++;
    if(x>w*.49 && y>h*.45 && r>200&&g<40&&b>120)magenta++;
}
for (const [name,count] of Object.entries({red,green,blue,magenta})) assert(count>w*h*.002,name+"の実画素なし: "+count);
console.log({w,h,red,green,blue,magenta});
