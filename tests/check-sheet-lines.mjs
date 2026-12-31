// 図面の白い紙面内部に線が実際に表示されているかを確認する。
// 見た目のスクリーンショットだけでは2点線の完全透明を見落とせるため数値で検査。
import {readFileSync} from "node:fs";
import assert from "node:assert/strict";
const image=readFileSync(process.argv[2]);
const m=/^P6\s+(\d+)\s+(\d+)\s+255\n/.exec(image.subarray(0,80).toString("latin1"));
assert(m);
const w=Number(m[1]),h=Number(m[2]),start=m[0].length;
assert(image.length===start+w*h*3);
let dark=0,white=0;
for(let y=Math.floor(h*.30);y<h*.74;y++)for(let x=Math.floor(w*.26);x<w*.73;x++){
    const i=start+3*(y*w+x),r=image[i],g=image[i+1],b=image[i+2];
    if(r<110&&g<110&&b<110)dark++;
    if(r>230&&g>230&&b>230)white++;
}
assert(white>w*h*.15,"紙面内の白画素が不足");
assert(dark>w*h*.0002,"紙面内部のベクトル線が不可視");
console.log({w,h,dark,white});
