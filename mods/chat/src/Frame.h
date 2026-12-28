// Trace the outside perimeter once, including the step beside the gear.
// Distances here are physical pixels, independent of the UI scale.
void chatFrame(float x,float y,float width,float strip,DWORD border){
    using V=nav::detail::NavVertex2D;
    V rim[96];
    float l=x*u-.5f,t=y*u-.5f,r=l+width*u,b=t+67*u,j=t+44*u,s=l+strip*u;
    int n=0;
    auto point=[&](float a,float c,float dx,float dy){
        rim[n++]={a-dx*.5f,c-dy*.5f,0,1,border};
        rim[n++]={a+dx*.5f,c+dy*.5f,0,1,border};
    };
    auto arc=[&](float a,float c,int quadrant){
        for(int i=0;i<=8;i++){
            float theta=(quadrant+i/8.f)*1.57079633f;
            float dx=cosf(theta),dy=sinf(theta);
            point(a+8*u*dx,c+8*u*dy,dx,dy);
        }
    };
    arc(l+8*u,t+8*u,2);
    arc(r-8*u,t+8*u,3);
    if(r-s>=9*u){
        arc(r-8*u,j-8*u,0);
        point(s,j,1,1);
    }else if(r>s+.1f){
        point(r,j,1,0);
        point(s,j,1,0);
    }
    arc(s-8*u,b-8*u,0);
    arc(l+8*u,b-8*u,1);
    rim[n]=rim[0];rim[n+1]=rim[1];
    nav::detail::BeginFlat(dev);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,n,rim,sizeof(V));
}
