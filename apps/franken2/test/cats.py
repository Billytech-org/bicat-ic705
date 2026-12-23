import sys,json,collections,re
sys.path.insert(0,'<work>/usb-debug-monitor/tests/golden'); import check
G=json.load(open('<work>/usb-debug-monitor/tests/golden/franken/expected.json'))
C={}
for l in open(sys.argv[1]): e=json.loads(l); C[e['id']]=e
card=check.Card(); check.check_franken(G,C,card)
cat=collections.Counter(); ex={}
for f in card.fail:
    k=re.sub(r'[0-9]+','N',f.split(': ',1)[1] if ': ' in f else f)[:60]; cat[k]+=1; ex.setdefault(k,f)
for k,v in cat.most_common(60): print(v,ex[k][:150])
