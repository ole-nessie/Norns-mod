#include <stdio.h>
#include <string.h>
#include "ui/param_page.h"
#include "ui/canvas.h"
#include "ui/console.h"
#include "storage.h"
#include "machines.h"
#include "fx.h"
#include "host.h"
#include "recorder.h"
static MachinePool pool;
static void dump(const Canvas& c, const char* name){
  char p[256]; snprintf(p,sizeof p,"%s.raw",name); FILE*f=fopen(p,"wb");
  for(int y=0;y<Canvas::kHeight;y++)for(int x=0;x<Canvas::kWidth;x++)fputc(c.at(x,y),f); fclose(f);
}
struct NoFiles: FileStore{ bool ready() const override{return true;} bool makeDir(const char*)override{return true;}
  int open(const char*,bool c)override{return c?0:-1;} bool append(int,const void*,uint32_t)override{return true;}
  bool writeAt(int,uint32_t,const void*,uint32_t)override{return true;} int readAt(int,uint32_t,void*,uint32_t)override{return 0;}
  uint32_t size(int)override{return 0;} void close(int)override{} bool remove(const char*)override{return true;}
  bool rename(const char*,const char*)override{return true;} int list(const char*,FileInfo*,int)override{return 0;} };
struct FakeHost: Host{ NetStatus netStatus() const override{ NetStatus s; s.mode=NetMode::Wifi; s.state=NetState::Up; strcpy(s.address,"192.168.1.23"); return s; }
  NetMode savedNetMode() const override{return NetMode::Wifi;} void saveNetMode(NetMode)override{}
  bool firmwareWaiting() const override{return false;} void installFirmware()override{} void discardFirmware()override{} };
struct NoDisk: Storage{ bool ready() const override{return true;} bool read(const char*,uint8_t*,int,int*)override{return false;} bool write(const char*,const uint8_t*,int)override{return true;} };
int main(){
  pool.prepare(48000);
  { PageState s; s.voice=pool.voice(1,kMachineSid); s.midiChannel=1; s.page=0;
    for(int i=0;i<8;i++) s.values[i]=s.voice->params()[i].initial; s.values[3]=38; s.lastTouched=3; s.loaded=s.loaded?s.loaded:0x203; Canvas c; drawParamPage(c,s); dump(c,"play"); }
  { PageState s; s.voice=pool.voice(0,kMachineEfmDrum); s.midiChannel=0; s.page=0; memcpy(s.kitName,"EFM SD",6);
    uint8_t v[8]={20,68,62,70,88,110,58,108}; memcpy(s.values,v,8); s.lastTouched=-1; s.loaded=s.loaded?s.loaded:0x203; Canvas c; drawParamPage(c,s); dump(c,"kit"); }
  { PageState s; s.voice=pool.voice(1,kMachineSid); s.midiChannel=1; s.strip=true; s.page=3;
    uint8_t v[6]={20,40,0,0,110,34}; memcpy(s.values,v,6); s.lastTouched=5; s.loaded=s.loaded?s.loaded:0x203; Canvas c; drawParamPage(c,s); dump(c,"mix"); }
  { PageState s; s.master=true; s.page=0; uint8_t v[5]={96,72,100,90,70}; memcpy(s.values,v,5); s.lastTouched=4; s.tempoTenths=1240; s.loaded=s.loaded?s.loaded:0x203; Canvas c; drawParamPage(c,s); dump(c,"delay"); }
  { PageState s; s.master=true; s.page=kFxMasterPage; s.values[0]=103; s.values[1]=11; s.values[2]=0; s.values[3]=1; s.lastTouched=1; s.load=37; s.limitTenths=25; s.loaded=s.loaded?s.loaded:0x203; Canvas c; drawParamPage(c,s); dump(c,"master"); }
  { DrumKitVoice* kit=(DrumKitVoice*)pool.voice(9,kMachineDrums); kit->select(3); kit->setPadValue(3,8+kPadRev,10);
    PageState s; s.voice=kit; s.midiChannel=9; s.page=1; for(int i=0;i<8;i++) s.values[i]=kit->value(8+i); s.lastTouched=5;
    s.loaded=0x203; s.flashing=0x200; Canvas c; drawParamPage(c,s); dump(c,"drums"); }
  { PageState s; s.voice=pool.voice(1,kMachineSid); s.midiChannel=1; s.page=0;
    for(int i=0;i<8;i++) s.values[i]=s.voice->params()[i].initial; s.values[3]=38; s.lastTouched=-1;
    s.loaded=0x207; s.silent=0x6; s.flashing=0x1; Canvas c; drawParamPage(c,s); dump(c,"mute"); }
  { static Synth synth(48000); synth.setPool(&pool); synth.perform({SynthOp::SetMachine,0,(int8_t)kMachineEfmDrum,0});
    static NoDisk disk; static Console con(synth,&disk); Canvas c;
    con.handle({PanelControl::Key,0,1},0); con.update(c,0); dump(c,"menu");
    con.handle({PanelControl::Key,2,1},0); con.update(c,0); dump(c,"setsave"); }
  { // RECORD page, mid-take: a loop with stems, 12 s in.
    static Synth synth(48000); synth.setPool(&pool);
    synth.perform({SynthOp::SetMachine,0,(int8_t)kMachineEfmDrum,0});
    synth.perform({SynthOp::SetMachine,1,(int8_t)kMachineSid,0});
    synth.perform({SynthOp::SetMachine,9,(int8_t)kMachineDrums,0});
    static RecordRing ring; ring.allocate(64u<<20); synth.setRecordRing(&ring);
    static NoFiles files; static RecordWriter writer(&files,&ring); static RecordControl rec(synth,&writer);
    static MidiQueue q; synth.addQueue(&q);
    static NoDisk disk; static Console con(synth,&disk); static FakeHost host; con.attach(&rec,&host);
    rec.mode=RecMode::Take; rec.stems=true;
    static float out[2*480];
    q.push({0xFA,0,0});
    for(int t=0;t<600;t++){ q.push({0xF8,0,0}); if(t%24==0) q.push({0x99,36,100}); synth.process(out,480,2); rec.service(); writer.service(); }
    rec.toggle();
    for(int t=600;t<600+24*25;t++){ q.push({0xF8,0,0}); if(t%24==0) q.push({0x99,36,100}); synth.process(out,480,2); rec.service(); writer.service(); }
    Canvas c;
    con.handle({PanelControl::Key,0,1},0);
    for(int i=0;i<8;i++) con.handle({PanelControl::Encoder,1,1},0);
    con.handle({PanelControl::Key,2,1},0); con.update(c,0); dump(c,"record");
    { PageState s; s.voice=pool.voice(1,kMachineSid); s.midiChannel=1; s.page=0;
      for(int i=0;i<8;i++) s.values[i]=s.voice->params()[i].initial; s.lastTouched=-1;
      s.loaded=0x203; s.recording=2; Canvas p; drawParamPage(p,s); dump(p,"recring"); }
    con.handle({PanelControl::Key,1,1},0);  // back to the menu
    con.handle({PanelControl::Encoder,1,1},0);
    con.handle({PanelControl::Key,2,1},0); con.update(c,0); dump(c,"network"); }
}
