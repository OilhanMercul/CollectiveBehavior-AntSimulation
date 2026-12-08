#define main harness_main
#include "headless_arena.cpp"
#undef main
int main(){
  PheromoneGrid g; g.clear();
  for(auto &c: g.cells) c = 1.0f;          // uniform field
  float L,R; int bad=0; double minL=1e9,maxL=0;
  for(int k=0;k<360;k++){ g.sense(37.0f, -51.0f, (float)k, L, R); minL=std::min(minL,(double)std::min(L,R)); maxL=std::max(maxL,(double)std::max(L,R)); }
  printf("uniform field: cells per sector min %.0f max %.0f (ideal %.1f)\n",minL,maxL,M_PI*20*20/8);
  // single marked cell at +45 deg (left) 1 cm ahead for heading 0: left in sim coords = negative z for heading +x? check sign
  g.clear(); int gx,gz; float x=0,z=0;
  // heading 0 => u=(1,0). leftComp = uz*dx-ux*dz = -dz >0  => dz<0 is "left"
  g.worldToCell(42.4f,-42.4f,gx,gz); g.cells[gz*1000+gx]=5; g.sense(0,0,0,L,R); printf("mark at left 45deg: L=%.1f R=%.1f\n",L,R);
  g.clear(); g.worldToCell(42.4f,42.4f,gx,gz); g.cells[gz*1000+gx]=5; g.sense(0,0,0,L,R); printf("mark at right 45deg: L=%.1f R=%.1f\n",L,R);
  g.clear(); g.worldToCell(60.f,0.f,gx,gz); g.cells[gz*1000+gx]=5; g.sense(0,0,0,L,R); printf("mark straight ahead: L=%.1f R=%.1f\n",L,R);
  g.clear(); g.worldToCell(-60.f,-6.f,gx,gz); g.cells[gz*1000+gx]=5; g.sense(0,0,0,L,R); printf("mark behind: L=%.1f R=%.1f\n",L,R);
  // turning sign: L>R => alpha>0 => forwardAngle decreases; new heading towards -z (left). consistent.
}
