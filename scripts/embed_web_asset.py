import sys, os
src, dst = sys.argv[1], sys.argv[2]
data = open(src, 'rb').read()
lines = []
lines.append('// 自动生成：把 网页控制台/index.html 内嵌进 exe，勿手改')
lines.append('// 重新生成：python scripts\\embed_web_asset.py "网页控制台\\index.html" "src\\console\\web_asset.h"')
lines.append('#pragma once')
lines.append('static const unsigned char kIndexHtml[] = {')
for i in range(0, len(data), 16):
    chunk = data[i:i+16]
    lines.append('    ' + ','.join(str(b) for b in chunk) + ',')
lines.append('};')
lines.append('static const unsigned int kIndexHtmlLen = %d;' % len(data))
open(dst, 'w', encoding='utf-8', newline='\n').write('\n'.join(lines) + '\n')
print('embedded %d bytes -> %s' % (len(data), dst))