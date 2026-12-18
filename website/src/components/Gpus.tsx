import { AiMagicIcon, GpuIcon, Video01Icon } from "@hugeicons/core-free-icons";
import { Icon } from "./Icon";

type Role = "Rendering" | "Decoding" | "AI";
const ICON = { Rendering: GpuIcon, Decoding: Video01Icon, AI: AiMagicIcon };

const APIS: { name: string; where: string; role: Role }[] = [
  { name: "Metal", where: "macOS", role: "Rendering" },
  { name: "Vulkan", where: "Linux, Windows", role: "Rendering" },
  { name: "Direct3D 11", where: "Windows", role: "Rendering" },
  { name: "OpenGL", where: "Every platform", role: "Rendering" },
  { name: "VideoToolbox", where: "macOS", role: "Decoding" },
  { name: "NVDEC", where: "NVIDIA GPUs", role: "Decoding" },
  { name: "VA-API", where: "Linux", role: "Decoding" },
  { name: "D3D11VA", where: "Windows", role: "Decoding" },
  { name: "CUDA", where: "NVIDIA GPUs", role: "AI" },
];

export function Gpus() {
  return (
    <section id="gpus" className="section wide" aria-labelledby="gpu-title">
      <p className="eyebrow eyebrow-green">Hardware</p>
      <h2 id="gpu-title" className="h2">
        Which GPUs are supported?
      </h2>
      <p className="lede">
        Every platform draws and decodes on the GPU. If the hardware can't handle a file, A1Edit quietly falls back to the CPU.
      </p>
      <ul className="gpus">
        {APIS.map((a) => (
          <li key={a.name} className="gpu">
            <span className={`gpu-icon role-${a.role.toLowerCase()}`}>
              <Icon icon={ICON[a.role]} size={20} />
            </span>
            <span className="gpu-name">{a.name}</span>
            <span className="gpu-where">{a.where}</span>
            <span className={`badge role-${a.role.toLowerCase()}`}>{a.role}</span>
          </li>
        ))}
      </ul>
    </section>
  );
}
