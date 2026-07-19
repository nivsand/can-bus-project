'use strict';

let nextLocalId = 1;

const state = {
  sourcePath: '',
  outputPath: '',
  slaves: [],
};

let validationResults = [];
let validateTimer = null;

const slavesContainer = document.getElementById('slavesContainer');
const summaryList = document.getElementById('summaryList');
const sourcePathInput = document.getElementById('sourcePathInput');
const outputPathInput = document.getElementById('outputPathInput');
const successScreen = document.getElementById('successScreen');
const successList = document.getElementById('successList');
const toast = document.getElementById('toast');

const slaveCardTemplate = document.getElementById('slaveCardTemplate');
const deviceCardTemplate = document.getElementById('deviceCardTemplate');

function showToast(message) {
  toast.textContent = message;
  toast.classList.remove('hidden');
  clearTimeout(showToast._timer);
  showToast._timer = setTimeout(() => toast.classList.add('hidden'), 4000);
}

function makeDevice() {
  return { name: '', currentLimitA: '5.0', defaultOn: false };
}

function nextSuggestedSlaveId() {
  const used = state.slaves
    .map((s) => parseInt(s.slaveId, 10))
    .filter((n) => Number.isInteger(n));
  if (used.length === 0) return '1';
  return String(Math.max(...used) + 1);
}

function makeSlave() {
  return {
    localId: nextLocalId++,
    slaveId: nextSuggestedSlaveId(),
    slaveName: '',
    collapsed: false,
    devices: [makeDevice()],
  };
}

function setDeviceCount(slave, count) {
  const clamped = Math.min(5, Math.max(1, count));
  if (clamped > slave.devices.length) {
    while (slave.devices.length < clamped) slave.devices.push(makeDevice());
  } else if (clamped < slave.devices.length) {
    slave.devices.length = clamped;
  }
}

function collectPayloadSlaves() {
  return state.slaves.map((s) => ({
    slaveId: s.slaveId,
    slaveName: s.slaveName,
    devices: s.devices.map((d) => ({
      name: d.name,
      currentLimitA: d.currentLimitA,
      defaultOn: d.defaultOn,
    })),
  }));
}

function scheduleValidation() {
  clearTimeout(validateTimer);
  validateTimer = setTimeout(runValidation, 150);
}

async function runValidation() {
  const payloadSlaves = collectPayloadSlaves();
  const result = await window.api.validateSlaves(payloadSlaves);
  validationResults = result.results || [];
  applyValidationToDom();
  renderSummary();
}

function applyValidationToDom() {
  state.slaves.forEach((slave, index) => {
    const cardEl = slavesContainer.querySelector(`[data-local-id="${slave.localId}"]`);
    if (!cardEl) return;
    const res = validationResults[index] || { slaveErrors: {}, deviceErrors: [] };

    setError(cardEl, 'error-slaveName', res.slaveErrors.slaveName);
    setError(cardEl, 'error-slaveId', res.slaveErrors.slaveId);
    setError(cardEl, 'error-deviceCount', res.slaveErrors.deviceCount);

    const deviceEls = cardEl.querySelectorAll('[data-role="device-card"]');
    deviceEls.forEach((deviceEl, devIndex) => {
      const devErrors = res.deviceErrors[devIndex] || {};
      setError(deviceEl, 'error-deviceName', devErrors.name);
      setError(deviceEl, 'error-deviceCurrent', devErrors.currentLimitA);
    });
  });
}

function setError(root, role, message) {
  const el = root.querySelector(`[data-role="${role}"]`);
  if (el) el.textContent = message || '';
}

function renderSummary() {
  summaryList.innerHTML = '';

  if (state.slaves.length === 0) {
    summaryList.innerHTML = '<p class="summary-empty">No slaves configured yet.</p>';
    return;
  }

  state.slaves.forEach((slave, index) => {
    const res = validationResults[index];
    const hasErrors =
      res && (Object.keys(res.slaveErrors).length > 0 || res.deviceErrors.some((d) => Object.keys(d).length > 0));

    const item = document.createElement('div');
    item.className = 'summary-item' + (hasErrors ? ' invalid' : '');
    item.innerHTML = `
      <strong>${escapeHtml(slave.slaveName || 'Unnamed Slave')}</strong>
      <div class="summary-meta">ID: ${escapeHtml(String(slave.slaveId || '?'))} · ${slave.devices.length} device${slave.devices.length === 1 ? '' : 's'}</div>
    `;
    summaryList.appendChild(item);
  });
}

function escapeHtml(value) {
  const div = document.createElement('div');
  div.textContent = value;
  return div.innerHTML;
}

function renderDeviceCard(slave, deviceIndex) {
  const node = deviceCardTemplate.content.cloneNode(true);
  const root = node.querySelector('[data-role="device-card"]');
  const device = slave.devices[deviceIndex];

  root.querySelector('[data-role="device-title"]').textContent = `Device ${deviceIndex + 1}`;

  const nameInput = root.querySelector('[data-role="deviceName"]');
  nameInput.value = device.name;
  nameInput.addEventListener('input', () => {
    device.name = nameInput.value;
    scheduleValidation();
  });

  const currentInput = root.querySelector('[data-role="deviceCurrent"]');
  currentInput.value = device.currentLimitA;
  currentInput.addEventListener('input', () => {
    device.currentLimitA = currentInput.value;
    scheduleValidation();
  });

  const toggleGroup = root.querySelector('[data-role="deviceState"]');
  const buttons = toggleGroup.querySelectorAll('.toggle-btn');
  function syncToggle() {
    buttons.forEach((btn) => {
      const isOn = btn.dataset.value === 'on';
      btn.classList.toggle('active', isOn === device.defaultOn);
    });
  }
  buttons.forEach((btn) => {
    btn.addEventListener('click', () => {
      device.defaultOn = btn.dataset.value === 'on';
      syncToggle();
      scheduleValidation();
    });
  });
  syncToggle();

  return node;
}

function renderSlaveCard(slave) {
  const node = slaveCardTemplate.content.cloneNode(true);
  const root = node.querySelector('[data-role="slave-card"]');
  root.dataset.localId = String(slave.localId);
  root.classList.toggle('collapsed', slave.collapsed);

  const header = root.querySelector('[data-role="slave-header"]');
  const titleEl = root.querySelector('[data-role="slave-title"]');
  titleEl.textContent = slave.slaveName ? slave.slaveName : `New Slave (ID ${slave.slaveId})`;

  header.addEventListener('click', (evt) => {
    if (evt.target.closest('[data-role="remove-slave"]')) return;
    slave.collapsed = !slave.collapsed;
    root.classList.toggle('collapsed', slave.collapsed);
  });

  root.querySelector('[data-role="remove-slave"]').addEventListener('click', () => {
    state.slaves = state.slaves.filter((s) => s.localId !== slave.localId);
    renderSlaves();
  });

  const nameInput = root.querySelector('[data-role="slaveName"]');
  nameInput.value = slave.slaveName;
  nameInput.addEventListener('input', () => {
    slave.slaveName = nameInput.value;
    titleEl.textContent = slave.slaveName ? slave.slaveName : `New Slave (ID ${slave.slaveId})`;
    scheduleValidation();
  });

  const idInput = root.querySelector('[data-role="slaveId"]');
  idInput.value = slave.slaveId;
  idInput.addEventListener('input', () => {
    slave.slaveId = idInput.value;
    titleEl.textContent = slave.slaveName ? slave.slaveName : `New Slave (ID ${slave.slaveId})`;
    scheduleValidation();
  });

  const countInput = root.querySelector('[data-role="deviceCount"]');
  countInput.value = slave.devices.length;
  countInput.addEventListener('input', () => {
    const count = parseInt(countInput.value, 10);
    if (Number.isInteger(count)) {
      setDeviceCount(slave, count);
      countInput.value = slave.devices.length;
      renderDevices(root, slave);
      scheduleValidation();
    }
  });

  renderDevices(root, slave);

  return node;
}

function renderDevices(cardRoot, slave) {
  const list = cardRoot.querySelector('[data-role="devices-list"]');
  list.innerHTML = '';
  slave.devices.forEach((_device, index) => {
    list.appendChild(renderDeviceCard(slave, index));
  });
}

function renderSlaves() {
  slavesContainer.innerHTML = '';
  state.slaves.forEach((slave) => {
    slavesContainer.appendChild(renderSlaveCard(slave));
  });
  renderSummary();
  scheduleValidation();
}

// ---------------------------------------------------------------------------
// Top-level controls
// ---------------------------------------------------------------------------

document.getElementById('addSlaveBtn').addEventListener('click', () => {
  state.slaves.push(makeSlave());
  renderSlaves();
});

document.getElementById('browseSourceBtn').addEventListener('click', async () => {
  const folder = await window.api.selectSourceFolder(state.sourcePath);
  if (folder) {
    state.sourcePath = folder;
    sourcePathInput.value = folder;
    window.api.saveSettings({ sourcePath: folder });
  }
});

document.getElementById('browseOutputBtn').addEventListener('click', async () => {
  const folder = await window.api.selectOutputFolder(state.outputPath);
  if (folder) {
    state.outputPath = folder;
    outputPathInput.value = folder;
    window.api.saveSettings({ outputPath: folder });
  }
});

document.getElementById('saveConfigBtn').addEventListener('click', async () => {
  const result = await window.api.saveConfig(collectPayloadSlaves());
  if (result.saved) showToast(`Configuration saved to ${result.filePath}`);
});

document.getElementById('loadConfigBtn').addEventListener('click', async () => {
  const result = await window.api.loadConfig();
  if (result.loaded) {
    state.slaves = result.slaves.map((s) => ({
      localId: nextLocalId++,
      slaveId: String(s.slaveId ?? ''),
      slaveName: s.slaveName || '',
      collapsed: false,
      devices: (Array.isArray(s.devices) ? s.devices : []).map((d) => ({
        name: d.name || '',
        currentLimitA: String(d.currentLimitA ?? ''),
        defaultOn: !!d.defaultOn,
      })),
    }));
    if (state.slaves.length === 0) state.slaves.push(makeSlave());
    renderSlaves();
    showToast('Configuration loaded.');
  } else if (result.error) {
    showToast(`Could not load configuration: ${result.error}`);
  }
});

document.getElementById('createBtn').addEventListener('click', async () => {
  await runValidation();
  const hasErrors = validationResults.some(
    (r) => Object.keys(r.slaveErrors).length > 0 || r.deviceErrors.some((d) => Object.keys(d).length > 0)
  );
  if (hasErrors || state.slaves.length === 0) {
    showToast('Fix the highlighted fields before creating projects.');
    return;
  }
  if (!state.sourcePath) {
    showToast('Select the CanBusSlave_next_gen source project first.');
    return;
  }
  if (!state.outputPath) {
    showToast('Select an output folder first.');
    return;
  }

  const payload = {
    sourcePath: state.sourcePath,
    outputPath: state.outputPath,
    slaves: collectPayloadSlaves().map((s) => ({
      slaveId: parseInt(s.slaveId, 10),
      slaveName: s.slaveName,
      devices: s.devices.map((d) => ({
        name: d.name,
        currentLimitA: parseFloat(d.currentLimitA),
        defaultOn: d.defaultOn,
      })),
    })),
  };

  const result = await window.api.createProjects(payload);

  if (result.success) {
    showSuccessScreen(result.results);
    return;
  }

  if (result.stage === 'cancelled') {
    showToast('Project creation cancelled. Nothing was changed.');
    return;
  }

  if (result.stage === 'validation') {
    validationResults = result.results;
    applyValidationToDom();
    renderSummary();
    showToast('Fix the highlighted fields before creating projects.');
    return;
  }

  if (result.stage === 'create') {
    showSuccessScreen(result.results);
    return;
  }

  showToast(result.message || 'Could not create Slave projects.');
});

function showSuccessScreen(results) {
  successList.innerHTML = '';
  results.forEach((r) => {
    const item = document.createElement('div');
    item.className = 'success-item' + (r.success ? '' : ' failed');
    if (r.success) {
      item.innerHTML = `
        <strong>${escapeHtml(r.slaveName)} (ID ${escapeHtml(String(r.slaveId))})</strong>
        <div class="path">${escapeHtml(r.destination)}</div>
        <button type="button" class="btn btn-secondary" data-path="${escapeHtml(r.destination)}">Open in Finder</button>
      `;
    } else {
      item.innerHTML = `
        <strong>${escapeHtml(r.slaveName)} (ID ${escapeHtml(String(r.slaveId))}) — failed</strong>
        <div class="path">${escapeHtml(r.message || 'Unknown error')}</div>
      `;
    }
    successList.appendChild(item);
  });

  successList.querySelectorAll('button[data-path]').forEach((btn) => {
    btn.addEventListener('click', () => window.api.openInFinder(btn.dataset.path));
  });

  successScreen.classList.remove('hidden');
}

document.getElementById('createAnotherBtn').addEventListener('click', () => {
  successScreen.classList.add('hidden');
  state.slaves = [makeSlave()];
  renderSlaves();
});

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------

async function init() {
  const settings = await window.api.loadSettings();
  state.sourcePath = settings.sourcePath || '';
  state.outputPath = settings.outputPath || '';
  sourcePathInput.value = state.sourcePath;
  outputPathInput.value = state.outputPath;

  state.slaves = [makeSlave()];
  renderSlaves();
}

init();
