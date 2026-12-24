import test from "node:test";
import assert from "node:assert/strict";
import { readFileSync, writeFileSync, mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { spawnSync } from "node:child_process";
import { Simulator } from "../../PinballEditor/src/simulator.js";

const root=fileURLToPath(new URL("../",import.meta.url));
const sample=JSON.parse(readFileSync(new URL("../../PinballEditor/public/red-baron.game.json",import.meta.url),"utf8"));
const executable=path.join(root,".local/game-tests/game-program-test.exe");
function run(game,actions){
  const directory=mkdtempSync(path.join(tmpdir(),"pinball-program-"));
  try {
    const source=path.join(directory,"game.json"),commands=path.join(directory,"actions.json");
    writeFileSync(source,JSON.stringify(game));writeFileSync(commands,JSON.stringify(actions));
    const result=spawnSync(executable,[source,commands],{encoding:"utf8",timeout:5000});
    assert.equal(result.status,0,result.stderr || result.error?.message);
    return JSON.parse(result.stdout);
  } finally {rmSync(directory,{recursive:true,force:true});}
}
function compare(game,actions){
  const simulator=new Simulator(game,{random:()=>0});
  const snapshot=()=>Object.fromEntries([...simulator.objects.values()].map(object=>[object.name,object.value]));
  const expected=[snapshot()];let time=0;
  for(const [action,value,port] of actions){
    if(action==="start")simulator.run("GameStart");
    else if(action==="arrival")simulator.click(value,port);
    else {simulator.tick(value-time);time=value;}
    expected.push(snapshot());
  }
  assert.equal(simulator.error,"");
  const actual=run(game,actions);
  assert.equal(actual.error,"");assert.deepEqual(actual.snapshots,expected);
  return actual.snapshots;
}
test("native interpreter matches Red Baron initialization, ACE, extra ball and game over",()=>{
  compare(sample,[["arrival","ARollover"],["start"],["arrival","ARollover"],["arrival","CRollover"],
    ["arrival","ERollover"],["arrival","ExtraBallWhenLit"],["arrival","BallDrain"],
    ["tick",100],["arrival","ARollover"],["arrival","EntryRampRollover"],
    ...Array.from({length:5},(_,i)=>[["tick",100+i*100],["arrival","BallDrain"]]).flat()]);
});
test("timed bonus and an interrupting arrival match the simulator",()=>{
  compare(sample,[["start"],...Array.from({length:3},(_,i)=>[["tick",i*100],["arrival","TopCenterAdvRollover"]]).flat(),
    ["arrival","BallDrain"],["tick",449],["tick",450],["tick",700],["arrival","EntryRampRollover"],["tick",1200]]);
});
test("stepped replay awards match the simulator through all three score thresholds",()=>{
  const actions=[["start"]];
  for(let i=0;i<60;i++) {actions.push(["tick",i*100]);for(const name of ["ARollover","CRollover","ERollover"])actions.push(["arrival",name]);}
  const states=compare(sample,actions);
  assert.equal(states.at(-1).GameCounter,3);
});
test("invalid source, methods, ports, colors and duplicate names are rejected",()=>{
  for(const edit of [
    game=>game.Rollovers.ARollover="if On {",
    game=>game.Rollovers.ARollover="ScoreCounter.Missing();",
    game=>game.bindings.hardware[0].port=24,
    game=>game.bindings.hardware[0].modes.On="NotAColor",
    game=>game.Counters.push("scorecounter"),
    game=>game.Rollovers.ARollover="if ScoreCounter.Add(1) {}",
  ]){const game=structuredClone(sample);edit(game);assert.notEqual(run(game,[]).error,"");}
});
test("recursive initialization and unsafe numbers fail without hanging",()=>{
  const game=structuredClone(sample);game.Behaviors["on-PowerOn"]="PowerOn.Run();";
  assert.notEqual(run(game,[]).error,"");
  game.Behaviors["on-PowerOn"]="ScoreCounter.Set(9007199254740992);";
  assert.notEqual(run(game,[]).error,"");
});
test("the supplied single-sensor bench game scores ten arrivals and ends",()=>{
  const game=JSON.parse(readFileSync(new URL("../docs/examples/single-sensor.game.json",import.meta.url),"utf8"));
  const states=compare(game,[["start"],...Array.from({length:10},(_,i)=>[["tick",i*100],["arrival","TestSensor"]]).flat()]);
  assert.equal(states.at(-1).ScoreCounter,1000);
  assert.equal(states.at(-1).GameActive,false);
});
test("Red Baron ramp repeats green, yellow, blue without awarding credits",()=>{
  const game=JSON.parse(readFileSync(new URL("../docs/examples/red-baron.game.json",import.meta.url),"utf8"));
  const ramp=["arrival","Ramp500Rollover"], color=["color","Ramp500Rollover"];
  const entry=["arrival","EntryRampRollover"];
  const result=run(game,[["start"],entry,color,...Array.from({length:7},(_,i)=>
    [ramp,["tick",100*(i+1)],color]).flat(),entry,color]);
  assert.equal(result.error,"");
  const green=0x008000,yellow=0xffff00,blue=0x0000ff;
  assert.deepEqual(result.colors,[green,yellow,blue,green,yellow,blue,green,yellow,green]);
  assert.deepEqual(result.snapshots.filter((_,i)=>i>=4 && i<=22 && (i-4)%3===0)
    .map(s=>s.ScoreCounter),[500,1500,1750,2250,3250,3500,4000]);
  assert.ok(result.snapshots.slice(1).every(s=>s.GameCounter===result.snapshots[1].GameCounter));
  assert.equal(result.snapshots.at(-1).RampValue,500);
});
test("Red Baron launches once, then requires points and excludes paid bonuses",()=>{
  const game=JSON.parse(readFileSync(new URL("../docs/examples/red-baron.game.json",import.meta.url),"utf8"));
  const ramp=["arrival","EntryRampRollover"];
  const result=run(game,[["start"],ramp,["tick",100],ramp,["arrival","TopLaneLeftAdvRollover"],
    ["tick",200],ramp,["tick",500],ramp,["arrival","MiddleCenterAdvRollover",6],
    ["tick",600],ramp,["done"]]);
  assert.equal(result.error,"");
  const s=result.snapshots;
  assert.deepEqual([1,2,4,9,10,12].map(i=>s[i].BallCounter),[0,1,1,2,2,2]);
  assert.equal(s[10].BonusCounter,1000);
  assert.equal(s[10].InternalCounter,s[9].InternalCounter+1);
  assert.equal(s[13].ScoreCounter,3000);
  assert.equal(s[13].GameActive,false);
  assert.equal(s[9].BallStartScore,2000);
  assert.equal(s[9].ScoreCounter,2000);
  game.Rollovers.LeftPropeller="ScoreCounter.Add(1);";
  const full=run(game,[["start"],ramp,...Array.from({length:5},(_,i)=>
    [["tick",100*(i+1)],["arrival","LeftPropeller"],ramp]).flat()]);
  assert.equal(full.error,"");
  assert.equal(full.snapshots.at(-1).ScoreCounter,5);
  assert.equal(full.snapshots.at(-1).GameActive,false);
  assert.equal(full.snapshots.at(-4).BonusDoubler,true);
  const extra=run(game,[["start"],ramp,...["ARollover","CRollover","ERollover","ExtraBallWhenLit"].map(n=>["arrival",n]),
    ["tick",100],ramp,["tick",200],ramp]);
  assert.equal(extra.error,"");
  assert.equal(extra.snapshots[6].ShootAgain,true);
  assert.equal(extra.snapshots.at(-1).ShootAgain,false);
  assert.equal(extra.snapshots.at(-1).BallCounter,1);
});
test("Red Baron flashes every lit sensor without changing the rollover result",()=>{
  const game=JSON.parse(readFileSync(new URL("../docs/examples/red-baron.game.json",import.meta.url),"utf8"));
  const sensors=game.bindings.hardware.filter(binding=>binding.kind==="sensorLed");
  const ports=["EntryRampRollover","ExtraBallWhenLit","Ramp500Rollover","ARollover",
    "CRollover","ERollover","MiddleCenterAdvRollover","TopCenterAdvRollover","TopLaneLeftAdvRollover",
    "TopLaneRightAdvRollover","BottomLaneLeftAdvRollover","LeftPropeller","RightPropeller"];
  assert.deepEqual(game.bindings.hardware.map(b=>[b.port,b.name]),ports.map((name,i)=>[i,name]));
  assert.equal(sensors.length,12);
  for(const {name} of sensors){
    const baseline=structuredClone(game);
    const flash=name+'.Show("Detected");';
    assert.ok(game.Rollovers[name].endsWith(flash),name);
    baseline.Rollovers[name]=game.Rollovers[name].slice(0,-flash.length);
    const color=["color",name];
    const actions=[["start"],["arrival",name],color,["tick",99],color,["tick",100],color];
    const actual=run(game,actions), expected=run(baseline,actions);
    assert.equal(actual.error,"",name);
    assert.equal(expected.error,"",name);
    assert.deepEqual(actual.snapshots,expected.snapshots,name);
    assert.deepEqual(actual.colors,[0x008000,0x008000,expected.colors[2]],name);
  }
});
test("Detected preserves sensor state, restarts and yields to later commands",()=>{
  const game=structuredClone(sample);
  game.Rollovers.ARollover='ARollover.Show("Detected");';
  game.Rollovers.CRollover='ARollover.Show("BlueMode");';
  game.Rollovers.ERollover='ARollover.Off();';
  const modes=game.bindings.hardware.find(b=>b.name==="ARollover").modes;
  modes.BlueMode="Blue";
  const hit=["arrival","ARollover"], color=["color","ARollover"], blue=["arrival","CRollover"];
  const result=run(game,[["start"],hit,color,["tick",99],color,hit,["tick",100],color,
    hit,color,blue,color,["tick",199],["arrival","ERollover"],color,
    ["tick",200],hit,color,["tick",300],color,hit,blue,color,["tick",400],color]);
  assert.equal(result.error,"");
  assert.equal(result.snapshots[2].ARollover,false);
  const green=0x008000;
  assert.deepEqual(result.colors,[green,green,0,green,255,0,green,0,255,255]);
  modes.Detected="Red";
  const wrap=run(game,[["start"],["tick",4294967246],hit,["tick",49],color,["tick",50],color]);
  assert.equal(wrap.error,"");
  assert.deepEqual(wrap.colors,[0xff0000,0]);
});

test("first-score guard resets after each ball and extra ball, after bonus settlement",()=>{
  const actions=[["start"],["arrival","ARollover"],["arrival","CRollover"],["arrival","ERollover"],
    ["arrival","ExtraBallWhenLit"],["arrival","TopLaneLeftAdvRollover"],["arrival","BallDrain"],
    ["arrival","EntryRampRollover"],["tick",100],["arrival","ARollover"],
    ["arrival","EntryRampRollover"],["arrival","BallDrain"],["tick",200],["arrival","EntryRampRollover"],
    ["arrival","CRollover"],["tick",300],["arrival","EntryRampRollover"]];
  const states=compare(sample,actions);
  assert.equal(states[8].ShootAgain,true);
  assert.equal(states[8].BallCounter,1);
  assert.equal(states[8].BallStartScore,states[8].ScoreCounter);
  assert.equal(states[11].ShootAgain,false);
  assert.equal(states[14].BallStartScore,states[14].ScoreCounter);
  assert.equal(states.at(-1).ShootAgain,false);
});

test("arrival cooldown is per physical port, accepts 100ms and preserves full awards",()=>{
  const game=structuredClone(sample);
  game.Rollovers.ARollover="ScoreCounter.Add(5000);";
  game.Rollovers.CRollover="ScoreCounter.Add(1);";
  game.Rollovers.ERollover="GameActive.Off();";
  const binding=game.bindings.hardware.find(b=>b.name==="ARollover");
  game.bindings.hardware.push({...structuredClone(binding),port:23});
  const states=compare(game,[["start"],["arrival","ARollover"],["arrival","ARollover"],
    ["tick",99],["arrival","ARollover"],["arrival","ARollover",23],["arrival","CRollover"],
    ["tick",100],["arrival","ARollover"],["arrival","ERollover"],["start"],["arrival","ARollover"]]);
  assert.equal(states[5].ScoreCounter,5000);
  assert.equal(states[7].ScoreCounter,10001);
  assert.equal(states[9].ScoreCounter,15001);
  assert.equal(states.at(-1).ScoreCounter,5000);
});

test("ignored chatter does not interrupt bonus; Get retains the full safe integer",()=>{
  const game=structuredClone(sample);
  game.Rollovers.ARollover="ScoreCounter.Add(1);";
  const states=compare(game,[["start"],["arrival","ARollover"],["arrival","TopLaneLeftAdvRollover"],
    ["arrival","BallDrain"],["tick",99],["arrival","ARollover"],["tick",100],["arrival","ARollover"]]);
  assert.equal(states[6].BonusCounter,1000);
  assert.equal(states.at(-1).BonusCounter,0);
  assert.equal(states.at(-1).ScoreCounter,2002);
  game.Behaviors["on-GameStart"]="ScoreCounter.LimitTo(9007199254740991); ScoreCounter.Set(1234567890123456); BallStartScore.LimitTo(9007199254740991); BallStartScore.Set(ScoreCounter.Get()); GameActive.On();";
  assert.equal(compare(game,[["start"]]).at(-1).BallStartScore,1234567890123456);
  game.Rollovers.ARollover="BallStartScore.Set(ScoreCounter.Get(1));";
  assert.notEqual(run(game,[]).error,"");
});
