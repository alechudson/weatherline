var test = require('node:test');
var assert = require('node:assert/strict');
var fs = require('fs');
var path = require('path');
var frame = require('../src/pkjs/frame');
var emit = require('../scripts/emit-layout');

test('layout.h matches the emitter', function() {
  var actual = fs.readFileSync(path.join(__dirname, '..', 'src', 'c', 'layout.h'), 'utf8');
  assert.equal(actual, emit.headerText());
});

function assertRoundInside(platform, center, radius) {
  var layout = frame.layouts[platform];
  var name;
  for (name in layout) {
    var rect = layout[name];
    if (typeof rect.w !== 'number' || typeof rect.h !== 'number') continue;
    var corners = [
      [rect.x, rect.y],
      [rect.x + rect.w, rect.y],
      [rect.x, rect.y + rect.h],
      [rect.x + rect.w, rect.y + rect.h]
    ];
    var i;
    for (i = 0; i < corners.length; i++) {
      var dx = corners[i][0] - center;
      var dy = corners[i][1] - center;
      var distance = Math.sqrt(dx * dx + dy * dy);
      assert.ok(distance <= radius, platform + ' ' + name + ' corner ' + corners[i].join(',') + ' is ' + distance);
    }
  }
}

function assertRectInside(platform, width, height) {
  var layout = frame.layouts[platform];
  var name;
  for (name in layout) {
    var rect = layout[name];
    if (typeof rect.w !== 'number' || typeof rect.h !== 'number') continue;
    assert.ok(rect.x >= 0 && rect.y >= 0, platform + ' ' + name + ' origin non-negative');
    assert.ok(rect.x + rect.w <= width, platform + ' ' + name + ' fits width ' + width);
    assert.ok(rect.y + rect.h <= height, platform + ' ' + name + ' fits height ' + height);
  }
  assert.ok(layout.plot.x - 5 >= 0, platform + ' chart left clears now ring');
  assert.ok(layout.plot.x + layout.plot.w + 5 <= width, platform + ' chart right clears now ring');
}

test('gabbro rectangle corners stay inside radius 124 of (130, 130)', function() {
  assertRoundInside('gabbro', 130, 124);
});

test('chalk rectangle corners stay inside radius 86 of (90, 90)', function() {
  assertRoundInside('chalk', 90, 86);
});

test('rectangular layouts fit inside their display bounds', function() {
  assertRectInside('emery', 200, 228);
  ['aplite', 'basalt', 'diorite', 'flint'].forEach(function(platform) {
    assertRectInside(platform, 144, 168);
  });
});
