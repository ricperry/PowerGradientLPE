const samples = document.querySelector('.samples')
const slider = samples.querySelector('input')
const [live, stock] = samples.querySelectorAll('img')
const controls = document.querySelector('.switcher')
const detail = document.querySelector('#detail')
const studies = {
  prism: [live.alt, stock.alt, detail.textContent],
  coil: [
    'A blue curve crosses above a coral loop',
    'Both passes of the loop are pink at the crossing',
    'Color follows the length of the stroke. The blue end crosses over the coral loop.'
  ],
  signal: [
    'A gold band tilts with the curved stroke',
    'A gold band runs vertically through the stroke',
    'The gold band stays perpendicular to the curve, even as the stroke changes width.'
  ]
}

function moveDivider() {
  samples.style.setProperty('--split', slider.value + '%')
}

slider.addEventListener('input', moveDivider)
moveDivider()
slider.hidden = controls.hidden = false
for (const button of controls.querySelectorAll('button')) {
  button.addEventListener('click', () => {
    const name = button.dataset.name
    live.src = 'images/studio/' + name + '.png'
    stock.src = 'images/studio/' + name + '-stock.png'
    ;[live.alt, stock.alt, detail.textContent] = studies[name]
    controls.querySelector('[aria-pressed="true"]').setAttribute('aria-pressed', 'false')
    button.setAttribute('aria-pressed', 'true')
  })
}

// Raw GitHub SVGs can open as a browser preview without the live path effects.
// Save the original bytes locally, keeping the repository page as a fallback.
for (const link of document.querySelectorAll('.example')) {
  link.addEventListener('click', async event => {
    if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return
    event.preventDefault()
    if (link.hasAttribute('aria-busy')) return
    link.setAttribute('aria-busy', 'true')
    const file = link.pathname.split('/').pop()
    try {
      const response = await fetch('https://raw.githubusercontent.com/ricperry/PowerGradientLPE/main/examples/' + file)
      if (!response.ok) throw new Error('Could not load ' + file)
      const save = document.createElement('a')
      save.download = file
      save.href = URL.createObjectURL(await response.blob())
      save.click()
      setTimeout(() => URL.revokeObjectURL(save.href), 30000)
    } catch {
      location.assign(link.href)
    } finally {
      link.removeAttribute('aria-busy')
    }
  })
}
