import subprocess,sys,re
# SSE instructions that fault on a memory operand not aligned to 16 bytes.
need=re.compile(r'\b(movaps|movapd|movdqa|movntps|movntdq|addps|subps|mulps|divps|addpd|subpd|mulpd|divpd|minps|maxps|sqrtps|shufps|shufpd|unpck[lh]p[sd]|andps|andnps|orps|xorps|andpd|andnpd|orpd|xorpd|cmp\w*ps|cmp\w*pd|cvtdq2ps|cvttps2dq|cvtps2dq|cvtps2pd|rcpps|rsqrtps|p(?:add|sub|mul|and|andn|or|xor|cmp|unpck|shuf|ack|min|max|avg|sad|madd|sll|srl|sra)\w*)\b')
out=subprocess.run(["i686-w64-mingw32-objdump","-d","-M","intel","--no-show-raw-insn",sys.argv[1]],capture_output=True,text=True).stdout
fn='';bad={};n=0
for l in out.splitlines():
    if l.endswith('>:'): fn=l.split('<',1)[1][:-2]; continue
    m=need.search(l)
    if not m or 'XMMWORD PTR' not in l: continue
    n+=1
    a=re.search(r'XMMWORD PTR (?:ds:)?(\[[^\]]*\]|0x[0-9a-f]+)',l).group(1)
    if a.startswith('0x') or 'esp' in a or 'ebp' in a: continue
    bad.setdefault(fn,[]).append(l.strip())
print(sys.argv[1],'aligned accesses',n,'through other pointers',sum(map(len,bad.values())),'in',len(bad),'functions')
for f,v in sorted(bad.items(),key=lambda q:-len(q[1]))[:int(sys.argv[2]) if len(sys.argv)>2 else 12]: print('  ',len(v),f[:110],'|',v[0][:90])
