// SPDX-License-Identifier: GPL-3.0-or-later
SHVIX int audioPlay(const wchar_t* path,float gain,int loop){
    try{
        if(!CanDispatch())return 0;
        auto* owner=canvasOwner(_ReturnAddress());
        return owner?g->sounds.Play(owner,g->pluginDir,path,gain,loop!=0):0;
    }catch(...){return 0;}
}
SHVIX int audioStop(int id){return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),id,0):0;}
SHVIX int audioVolume(int id,float gain){return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),id,1,gain):0;}
SHVIX int audioPlaying(int id){return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),id,2):0;}
SHVIX int audioState(int id,uint64_t* samples,float* gain){
    return CanDispatch()?g->sounds.Access(canvasOwner(_ReturnAddress()),id,2,0,samples,gain):0;
}
static const shvi_sound_v1 soundApi{sizeof(shvi_sound_v1),1,0,audioPlay,audioStop,audioVolume,audioPlaying,audioState};
