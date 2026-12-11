#include "MidiPianoRollEditor.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace
{
    void check (bool ok, const char* what)
    {
        if (! ok) { std::cerr << "FAIL: " << what << std::endl; std::exit(1); }
    }

    Project::MidiEvent event (int type, double time, int data1, int data2=0)
    {
        Project::MidiEvent e; e.track=0; e.type=type; e.timeSec=time; e.channel=1; e.data1=data1; e.data2=data2; return e;
    }
}

int main()
{
    std::vector<Project::MidiEvent> in;
    auto on=event(0,0.06,60,100); on.lengthSec=0.12; in.push_back(on);
    in.push_back(event(1,0.18,60,0));
    auto cc=event(2,0.07,7,64); in.push_back(cc);
    auto other=event(3,0.08,4); in.push_back(other);

    MidiPianoRollEditor editor(in,0,1,{});
    (void) editor;   // constructor normalize no mutation
    // Use separate editors per transform with onApply capture.
    std::vector<Project::MidiEvent> applied;
    MidiPianoRollEditor transpose(in,0,1,[&applied](std::vector<Project::MidiEvent> e){applied=std::move(e);});
    transpose.transposeNotes(1);
    int noteOns=0,noteOffs=0,ccs=0,programs=0;
    for (const auto& e:applied)
    {
        if(e.type==0){++noteOns;check(e.data1==61,"transpose noteOn");}
        if(e.type==1){++noteOffs;check(e.data1==61,"matching noteOff transpose");}
        if(e.type==2){++ccs;check(e.data1==7 && e.data2==64,"CC preserved");}
        if(e.type==3){++programs;check(e.data1==4,"Program preserved");}
    }
    check(noteOns==1 && noteOffs==1 && ccs==1 && programs==1,"all event types preserved");

    applied.clear(); MidiPianoRollEditor velocity(in,0,1,[&applied](std::vector<Project::MidiEvent> e){applied=std::move(e);});
    velocity.adjustVelocity(8);
    for(const auto& e:applied) if(e.type==0) check(e.data2==108,"velocity +8"); else check(e.data2!=108,"only noteOn velocity changed");

    applied.clear(); 
    std::vector<Project::MidiEvent> quantizeIn;
    auto quantizeOn=event(0,0.08,60,100); quantizeOn.lengthSec=0.1; quantizeIn.push_back(quantizeOn);
    quantizeIn.push_back(event(1,0.18,60,0));
    quantizeIn.push_back(cc);
    MidiPianoRollEditor quantize(quantizeIn,0,1,[&applied](std::vector<Project::MidiEvent> e){applied=std::move(e);});
    quantize.quantizeNotes();
    bool sawOn=false,sawOff=false;
    for(const auto& e:applied)
    {
        if(e.type==0){sawOn=true;check(std::abs(e.timeSec-0.125)<1e-6,"quantize start");check(e.timeSec+e.lengthSec>e.timeSec,"duration positive");}
        if(e.type==1){sawOff=true;check(e.timeSec>=0.125,"noteOff end");}
        if(e.type==2)check(std::abs(e.timeSec-cc.timeSec)<1e-9,"CC time untouched by quantize");
    }
    check(sawOn && sawOff,"matching noteOff quantized");

    applied.clear(); MidiPianoRollEditor humanize(in,0,1,[&applied](std::vector<Project::MidiEvent> e){applied=std::move(e);});
    humanize.humanizeNotes();
    for(const auto& e:applied)
        if(e.type==0)
        {
            // Find matching noteOff + verify duration remains original duration + applied shift.
            bool matching=false;
            for(const auto& off:applied)
                if(off.type==1 && off.channel==e.channel && off.data1==e.data1 && off.timeSec +1e-9 >= e.timeSec)
                { matching=true; check(std::abs((off.timeSec-e.timeSec)-0.12)<1e-6,"humanize keeps duration"); break; }
            check(matching,"humanize matching noteOff");
            check(e.data2>=1 && e.data2<=127,"humanize velocity range");
        }

    std::cout<<"MidiPianoRollTests OK"<<std::endl;
    return 0;
}
