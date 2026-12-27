"""Mejora en directo de la camara de la tableta (contraluz fuerte, poca luz). Todo en planos I420, rango completo.
   enhance.py prueba|mide in.mkv [out.png]      -> compara con el original
   enhance.py directo URL                       -> I420 por la salida estandar, 1280x720"""
import sys,time,subprocess,cv2,numpy as np
cv2.setNumThreads(3)
W,H=1280,720; CARAS='face_detection_yunet.onnx'; R=cv2.resize; AR=cv2.INTER_AREA; k3=np.ones((3,3),np.uint8); E=cv2.getStructuringElement(cv2.MORPH_ELLIPSE,(17,17))
B=lambda x,s:cv2.GaussianBlur(x,(0,0),s)
YY,XX=np.mgrid[0:H//8,0:W//8].astype(np.float32)
class Mejora:
    def __init__(s,velo=.6,abre=.9,tinte=.95,viveza=1.1,memoria=.12,nitidez=.9):
        s.nit=nitidez
        s.velo,s.abre,s.tinte,s.mem,s.viv=velo,abre,tinte,memoria,viveza; s.y=None; s.det=None; s.n=0; s.cara=None; s.luz=None; s.hay=0.; s.vista=False; s.sin=999; s.tono=0.; s.lib=None; s.k=None; s.t=None; s.mov=0
    def busca(s,y):
        """Donde hay una cara, una vez por segundo. Solo donde: ni se reconoce ni se guarda."""
        if s.det is None: s.det=cv2.FaceDetectorYN.create(CARAS,'',(480,270),.6,.3,20)
        s.det.setScoreThreshold(.35 if s.hay>.5 else .6)      # si ya la veia, basta con menos
        g=R(y,(480,270),interpolation=AR); g=cv2.convertScaleAbs(g); _,f=s.det.detect(cv2.merge([g,g,g]))
        if f is None: return None
        f=max(f,key=lambda x:x[2]*x[3]); return np.array([f[0]+f[2]/2,f[1]+f[3]/2,f[2],f[3]])*(160/480) if f[3]>32 else None
    def piel(s,c,frio,y):
        """la correccion que hay que sumar: en la cara, la luz que le da se equilibra para que la piel sea piel; fuera, solo el tinte frio"""
        if s.n%(10 if s.vista else 5)==0:
            k=s.busca(s.y); s.vista=k is not None
            if s.vista: s.cara=k if s.cara is None or s.sin>60 else s.cara*.4+k*.6
        # al girarse o taparse la cara se pierde un momento: la correccion espera 8 s y luego se va despacio
        s.n+=1; s.sin=0 if s.vista else s.sin+1; q=1. if s.sin<80 else 0.; s.hay+=(q-s.hay)*(.12 if q else .03)
        if s.cara is None or s.hay<.02: return frio
        x,yy,w,h=s.cara; d=np.hypot((XX-x)/(w*.64),(YY-yy-h*.14)/(h*.8))
        m=(np.hypot((XX-x)/(w*.45),(YY-yy)/(h*.5))<1)&(y>45)&(y<225)
        if m.sum()>25 and s.vista:
            s.tono=s.tono*.8+np.median(c[m],0)[1]*.2 if s.luz is not None else np.median(c[m],0)[1]
            l=np.median(y[m]); o=np.array([-9.,12.])-np.median(c[m],0); o=np.clip(o,-40,40)
            v=np.array([o[0],o[1],l],np.float32); s.luz=v if s.luz is None else s.luz*.9+v*.1
        if s.luz is None: return frio
        p=np.clip((1.75-d)/.85,0,1); p=(p*p*(3-2*p)*s.hay)[:,:,None]      # la cara entera y un borde ancho y suave
        g=(np.clip(y/s.luz[2],0,1.3)**.75)[:,:,None]*s.luz[None,None,:2]        # la luz tine en proporcion al brillo
        a=np.clip(1-np.abs(c[:,:,1:]-s.tono)/50,0,1)  # lo que no tiene el color de la cara, fuera
        return frio*(1-p*a)+g*p*a
    def __call__(s,Y,U,V):
        w,h=W//8,H//8; f=Y.astype(np.float32); C=cv2.merge([U,V]).astype(np.float32)-128
        p=B(R(f,(w,h),interpolation=AR),.8)
        if s.y is None: s.y,s.c,s.p=f,C,p
        else:       # junta fotogramas donde nada se mueve; el movimiento, solo en el brillo y en grande
            l=float(np.clip(np.median((p+4)/(s.p+4)),.75,1.33))   # la luz cambia para todos: no es movimiento
            s.y*=l; s.p*=l; d=np.abs(p-s.p); a=np.clip((d-2.5)/4,0,1)
            a=s.mem+(1-s.mem)*np.clip(B(cv2.dilate(a,k3),1.2)*1.2,0,1); s.mov=float((a>.5).mean()); s.p+=(p-s.p)*a
            L=R(a,(W,H)); s.y+=(f-s.y)*L; s.lib=s.lib*(1-L)+L if s.lib is not None else L; A=R(np.maximum(a*.7,.08),(W//2,H//2)); s.c+=(C-s.c)*cv2.merge([A,A])
        q=R(s.y,(w,h),interpolation=AR)
        # donde acaba de haber movimiento no hay nada que juntar: ahi se suaviza un poco en el sitio
        x=s.y
        if s.lib is not None:
            s.lib*=.93; k=np.argwhere(R(s.lib,(w,h),interpolation=AR)>.06)
            if len(k):      # solo el rectangulo donde hace falta: es lo mas caro
                (y0,x0),(y1,x1)=k.min(0)*8,(k.max(0)+1)*8; b=cv2.bilateralFilter(cv2.convertScaleAbs(s.y[y0:y1,x0:x1]),5,45,2).astype(np.float32)
                x=s.y.copy(); x[y0:y1,x0:x1]+=(b-x[y0:y1,x0:x1])*np.minimum(s.lib[y0:y1,x0:x1]*1.2,.85)
        # velo: lo mas oscuro de cada entorno, que casi siempre es algo negro
        m=B(cv2.erode(B(q,1),E),9); s.k=m if s.k is None else s.k*.93+m*.07
        v=np.minimum(s.k*s.velo,70); e=np.maximum(cv2.bilateralFilter(q,0,30,8)-v,0)*255/(255-v)
        # abre los medios tonos segun el brillo del entorno; ni el negro (ruido) ni lo claro
        g=np.clip((e/255+1e-3)**(-.45*s.abre),1,2.1); g=1+(g-1)*np.clip((e-4)/24,0,1)
        if s.lib is not None: g=1+(g-1)*(1-.65*np.minimum(R(s.lib,(w,h),interpolation=AR)*1.2,1))   # menos aclarar donde aun hay grano
        G=g*255/(255-v)
        y=(x-R(v,(W,H)))*R(G,(W,H)); y-=np.maximum(y-215,0)*.35
        # devuelve el detalle fino que se lleva la limpieza: en los bordes, no en el grano ni donde algo se mueve
        d=y-cv2.GaussianBlur(y,(5,5),1.1); d=np.sign(d)*np.minimum(np.maximum(np.abs(d)-1.2,0),14)*s.nit; y+=d if s.lib is None else d*(1-.7*np.minimum(s.lib,1))
        # color: sin manchas (en pequeno, respetando bordes), sin el tinte de cada zona, y apagado en lo oscuro
        c=R(s.c,(W//4,H//4),interpolation=AR); c=np.dstack([cv2.bilateralFilter(c[:,:,i],5,24,2) for i in (0,1)])
        # el tinte que se quita es solo el frio de las pantallas, verde o cian, segun el de cada zona: madera y piel, como estan
        b=R(c,(w,h),interpolation=AR); n=np.clip((q-14)/8,0,1)*np.clip((236-q)/25,0,1); N=B(n,9)+.08
        t=np.dstack([B(np.clip(b[:,:,i],-30,30)*n,9)/N for i in (0,1)]); s.t=t if s.t is None else s.t*.9+t*.1
        f=np.clip(-s.t[:,:,1]/3,0,1)*n*s.tinte; b=-s.t*f[:,:,None]
        c=c+R(s.piel(R(c,(w,h),interpolation=AR),b,q).astype(np.float32),(W//4,H//4))
        z=np.clip((e-3)/24,.25,1)*np.minimum(g,1.35); z=z*np.clip((250-q)/40,.2,1)*s.viv; T=(W//4,H//4)
        c=c*R(z,T)[:,:,None]; c=R(c,(W//2,H//2),interpolation=cv2.INTER_LINEAR)+128
        return cv2.convertScaleAbs(np.maximum(y,0)),cv2.convertScaleAbs(c[:,:,0]),cv2.convertScaleAbs(c[:,:,1])
def planos(b):
    a=np.frombuffer(b,np.uint8); n=W*H; return a[:n].reshape(H,W),a[n:n*5//4].reshape(H//2,W//2),a[n*5//4:].reshape(H//2,W//2)
def bgr(p): # rango completo
    Y=p[0].astype(np.float32); u,v=[R(x,(W,H)).astype(np.float32)-128 for x in p[1:]]
    return np.clip(cv2.merge([Y+1.772*u,Y-.344*u-.714*v,Y+1.402*v]),0,255).astype(np.uint8)
def abre(args):
    q=subprocess.Popen(['ffmpeg','-nostdin','-loglevel','error']+args+['-pix_fmt','yuvj420p','-f','rawvideo','-'],stdout=subprocess.PIPE,bufsize=W*H*3)
    while True:
        b=q.stdout.read(W*H*3//2)
        if len(b)<W*H*3//2: return
        yield b
if __name__=='__main__':
    M=Mejora()
    if sys.argv[1]=='directo':
        o=sys.stdout.buffer
        ent=['-use_wallclock_as_timestamps','1','-fflags','nobuffer','-flags','low_delay','-i',sys.argv[2]]
        # siempre la ultima imagen: si una tarda, las que esperaban se tiran en vez de hacer cola y verse el pasado
        import threading
        hay=threading.Condition(); u=[None,False]
        def lector():
            for b in abre(ent+['-fps_mode','passthrough']):
                with hay: u[0]=b; hay.notify()
            with hay: u[1]=True; hay.notify()
        threading.Thread(target=lector,daemon=True).start()
        while True:
            with hay:
                while u[0] is None and not u[1]: hay.wait()
                b,u[0]=u[0],None
            if b is None: break
            for p in M(*planos(b)): o.write(p.tobytes())
            o.flush()
        sys.exit()
    a=[];z=[];T=[]
    for b in abre(['-i',sys.argv[2],'-fps_mode','passthrough']):
        p=planos(b); t=time.time(); r=M(*p); T.append(time.time()-t); a.append(p); z.append(r)
    print(len(a),'fotogramas; %.0f ms de media, %.0f el peor; se mueve %.0f%%'%(1000*np.mean(T),1000*max(T),100*M.mov))
    for n,q in (('original',a),('final',z)):
        x=[np.stack([i[c][::5,::5] if c==0 else i[c][::3,::3] for i in q[-16:]]).astype(np.float32) for c in (0,1,2)]; m=x[0].mean(0); g=(m>40)&(m<120); d=x[0].std(0)
        print('%-9s ruido Y %.2f (%.1f%%) U %.2f V %.2f  negro<8 %.1f%%  quemado>245 %.1f%%'%(n,np.median(d[g]),100*np.median(d[g]/m[g]),np.median(x[1].std(0)),np.median(x[2].std(0)),100*(m<8).mean(),100*(m>245).mean()))
    if sys.argv[1]=='prueba':
        cv2.imwrite(sys.argv[3],np.vstack([np.hstack([R(bgr(q[i]),(960,540),interpolation=AR) for q in (a,z)]) for i in (len(a)*2//5,len(a)*7//10,len(a)-3)]))
