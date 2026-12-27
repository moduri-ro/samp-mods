#include "../src/Control.h"
#include <cassert>
#include <initializer_list>
int main(){
    using namespace Cruise;
    assert(lockSpeed(60.49f)==60 && lockSpeed(60.5f)==61);
    assert(lockSpeed(79.49f)==79 && lockSpeed(79.5f)==80);
    for(int dt : {8,16,33}) for(int load : {12,65,155}){
        SpeedHold hold;
        float speed=79.49f;
        for(int t=dt;t<=6000;t+=dt){
            short pedal=hold.update(79,speed,false,t);
            speed+=(pedal-load)*dt*.00008f;
        }
        assert(std::abs(speed-79.f)<.1f);
        assert(hold.update(79,81,true,6100)==255 && hold.base==65.f);
    }
    assert(demand(120,116,false)==255);
    assert(demand(120,122,false)==0);
    assert(demand(120,150,true)==255);
    ChatGuard guard;
    assert(guard.update(true,0));
    assert(guard.update(true,24));
    assert(guard.update(false,4));
    assert(!guard.update(false,4) && guard.held==4);
    assert(!guard.update(false,0) && !guard.held);
    assert(!guard.update(false,16) && !guard.held);
    bool active=false;
    for(int i=0;i<6;++i){
        auto press=inputAction(active,false,true,false,true,false);
        assert(press==Action::Arm);
        assert(inputAction(false,true,true,false,false,false)==Action::Keep);
        active=inputAction(false,press==Action::Arm,true,false,false,true)==Action::Engage;
        assert(active);
    }
    assert(inputAction(true,false,true,true,false,false)==Action::Cancel);
    assert(inputAction(false,false,true,false,false,true)==Action::Keep);
    assert(inputAction(false,false,true,true,false,false)==Action::Engage);
    assert(inputAction(true,false,true,false,true,false)==Action::Arm);
    assert(inputAction(true,false,false,false,true,false)==Action::Cancel);
    assert(inputAction(true,false,true,true,true,false)==Action::Cancel);
    Watch car{0,0,0,120};
    assert(!car.blocked(220,7,0,119,false));
    assert(car.blocked(240,7,0,70,false));
    assert(car.blocked(440,7,0,118,false));
    Watch slow{0,0,0,5};
    assert(!slow.blocked(220,.30f,0,5,false));
    assert(slow.blocked(440,.31f,0,5,false));
    Watch run{0,0,0,0};
    assert(!run.blocked(499,0,0,0,true));
    assert(!run.blocked(500,1,0,0,true));
    assert(run.blocked(1000,1.01f,0,0,true));
}
