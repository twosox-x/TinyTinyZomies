// (stub, replaced below)
registerVehicleModel("humvee_base", buildHumvee({ damage: 0 }));
R20.scene({ id: "gun", label: "Gun Humvee", controls: [],
  enter() { const v = makeVehicleInst("humvee_base"); this.v = v; streetSlab(10, 30); frameOn(v.outer, 1.2); say("stub"); },
  update(dt) { if (R20.spin) this.v.outer.rotation.y += dt * 0.35; this.v.update(dt); },
  info() { return [["Status", "stub"]]; } });
